/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <QBuffer>
#include <QFile>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPaintEngine>
#include <QPainterPath>
#include <QTextStream>

#include <QStringConverter>

#include <limits>
#include <unordered_map>

#include "svggenerator.h"
#include "types/bytearray.h"
#include "engraving/dom/engravingitem.h"
#include "engraving/dom/barline.h"
#include "engraving/dom/bracket.h"
#include "engraving/dom/chord.h"
#include "engraving/dom/chordrest.h"
#include "engraving/dom/image.h"
#include "engraving/dom/imageStore.h"
#include "engraving/dom/ledgerline.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/measurebase.h"
#include "engraving/dom/mscore.h"
#include "engraving/dom/note.h"
#include "engraving/dom/page.h"
#include "engraving/dom/stafflines.h"
#include "engraving/dom/system.h"

#include "modularity/ioc.h"
#include "global/iapplication.h"

#include "log.h"

///////////////////////////////////////////////////////////////////////////////
// FOR GRADIENT FUNCTIONALITY THAT IS NOT IMPLEMENTED (YET):
//
//#if QT_POINTER_SIZE == 8 // 64-bit versions
//
//static uint INTERPOLATE_PIXEL_256(uint x, uint a, uint y, uint b) {
//    quint64 t = (((quint64(x)) | ((quint64(x)) << 24)) & 0x00ff00ff00ff00ff) * a;
//    t += (((quint64(y)) | ((quint64(y)) << 24)) & 0x00ff00ff00ff00ff) * b;
//    t >>= 8;
//    t &= 0x00ff00ff00ff00ff;
//    return (uint(t)) | (uint(t >> 24));
//}
//
//static uint PREMUL(uint x) {
//    uint a = x >> 24;
//    quint64 t = (((quint64(x)) | ((quint64(x)) << 24)) & 0x00ff00ff00ff00ff) * a;
//    t = (t + ((t >> 8) & 0xff00ff00ff00ff) + 0x80008000800080) >> 8;
//    t &= 0x000000ff00ff00ff;
//    return (uint(t)) | (uint(t >> 24)) | (a << 24);
//}
//
//#else // 32-bit versions
//
//static uint INTERPOLATE_PIXEL_256(uint x, uint a, uint y, uint b) {
//    uint t = (x & 0xff00ff) * a + (y & 0xff00ff) * b;
//    t >>= 8;
//    t &= 0xff00ff;
//
//    x = ((x >> 8) & 0xff00ff) * a + ((y >> 8) & 0xff00ff) * b;
//    x &= 0xff00ff00;
//    x |= t;
//    return x;
//}
//
//#if defined(Q_CC_RVCT)
//#  pragma push
//#  pragma arm
//#endif
//
//#if defined(Q_CC_RVCT)
//#  pragma pop
//#endif
//
//static uint PREMUL(uint x) {
//    uint a = x >> 24;
//    uint t = (x & 0xff00ff) * a;
//    t = (t + ((t >> 8) & 0xff00ff) + 0x800080) >> 8;
//    t &= 0xff00ff;
//
//    x = ((x >> 8) & 0xff) * a;
//    x = (x + ((x >> 8) & 0xff) + 0x80);
//    x &= 0xff00;
//    x |= t | (a << 24);
//    return x;
//}
//#endif
//
/*#define INV_PREMUL(p)                                   \
    (qAlpha(p) == 0 ? 0 :                               \
    ((qAlpha(p) << 24)                                  \
     | (((255*qRed(p))/ qAlpha(p)) << 16)               \
     | (((255*qGreen(p)) / qAlpha(p))  << 8)            \
     | ((255*qBlue(p)) / qAlpha(p))))
*/
///////////////////////////////////////////////////////////////////////////////

static void translate_color(const QColor& color, QString* color_string,
                            QString* opacity_string)
{
    Q_ASSERT(color_string);
    Q_ASSERT(opacity_string);

    *color_string
        =QString::fromLatin1("#%1%2%3")
          .arg(color.red(), 2, 16, QLatin1Char('0'))
          .arg(color.green(), 2, 16, QLatin1Char('0'))
          .arg(color.blue(), 2, 16, QLatin1Char('0'));
    *opacity_string = QString::number(color.alphaF());
}

static QString omrReal(qreal value)
{
    return QString::number(value, 'f', 3);
}

static void translate_dashPattern(QVector<qreal> pattern, const qreal& width, QString* pattern_string)
{
    Q_ASSERT(pattern_string);

    // Note that SVG operates in absolute lengths, whereas Qt uses a length/width ratio.
    foreach (qreal entry, pattern) {
        if (entry < 0) {
            entry = -entry;
        }
        *pattern_string += QString::fromLatin1("%1,").arg(entry * width);
    }

    pattern_string->chop(1);
}

// Gets the contents of the SVG class attribute, based on element type/name
static QString getClass(const mu::engraving::EngravingItem* e)
{
    QString eName;

    // Add element type as "class"
    if (e == NULL) {
        return eName; // e should never be null, this is extra-cautious
    }
    eName = e->typeName();

    // Future sub-typing code goes here

    return eName;
}

class SvgPaintEnginePrivate
{
    muse::GlobalInject<muse::IApplication> application;

public:
    SvgPaintEnginePrivate()
    {
        size = QSize();
        viewBox = QRectF();
        outputDevice = 0;
        resolution = mu::engraving::DPI;

        attributes.title = QLatin1String("MuseScore Studio SVG Document");
        attributes.description = QString("Generated by MuseScore Studio %1").arg(application()->version().toString());
// UNUSED
//        attributes.font_family = QLatin1String("serif");
//        attributes.font_size = QLatin1String("10pt");
//        attributes.font_style = QLatin1String("normal");
//        attributes.font_weight = QLatin1String("normal");
//
//        numGradients = 0;
    }

    QSize size;
    QRectF viewBox;
    QIODevice* outputDevice;
    QTextStream* stream;
    int resolution;

    QString header;
//    QString defs; // NEEDED FOR GRADIENTS
    QString body;

    QBrush brush;
    QPen pen;
    QTransform transform;
//    QFont font;  // UNUSED

// GRADIENTS NOT IMPLEMENTED (YET)
//    QString generateGradientName() {
//        ++numGradients;
//        currentGradientName = QString::fromLatin1("gradient%1").arg(numGradients);
//        return currentGradientName;
//    }
//
//    QString currentGradientName;
//    int numGradients;

    struct _attributes {
        QString title;
        QString description;
// UNUSED STRUCT MEMBERS:
//        QString font_weight;
//        QString font_size;
//        QString font_family;
//        QString font_style;
//        QString stroke, strokeOpacity;
//        QString dashPattern, dashOffset;
//        QString fill, fillOpacity;
    } attributes;
};

static inline QPaintEngine::PaintEngineFeatures svgEngineFeatures()
{
    return QPaintEngine::PaintEngineFeatures(
        QPaintEngine::AllFeatures
        & ~QPaintEngine::PatternBrush
        & ~QPaintEngine::PerspectiveTransform
        & ~QPaintEngine::ConicalGradientFill
        & ~QPaintEngine::PorterDuff);
}

class SvgPaintEngine : public QPaintEngine
{
    friend class SvgGenerator; // for setElement()

    Q_DECLARE_PRIVATE(SvgPaintEngine)

private:
    QString stateString;
    QTextStream stateStream;
    SvgPaintEnginePrivate* d_ptr;

// Qt translates everything. These help avoid SVG transform="translate()".
    qreal _dx { 0.0 };
    qreal _dy { 0.0 };

protected:
// The mu::engraving::EngravingItem being generated right now
    const mu::engraving::EngravingItem* _element = NULL;
    bool _omrLabelsEnabled = false;
    bool _omrGroupOpen = false;
    size_t _omrPageIndex = 0;
    size_t _omrRenderIndex = 0;
    size_t _omrObjectIndex = 0;
    std::unordered_map<const mu::engraving::EngravingObject*, QString> _omrObjectIds;
    qreal _omrCoordinateOffsetX = 0.0;
    qreal _omrCoordinateOffsetY = 0.0;
    qreal _omrSpatium = 0.0;
    QRectF _omrSourcePageRect;
    QRectF _omrExportedPageRect;

    void writeImage(const QRectF& r, const QByteArray& imageData, const QString& mimeFormat);

// SVG strings as constants
#define SVG_SPACE    ' '
#define SVG_QUOTE    "\""
#define SVG_COMMA    ","
#define SVG_GT       ">"
#define SVG_MM       "mm"
#define SVG_NONE     "none"
#define SVG_EVENODD  "evenodd"
#define SVG_BUTT     "butt"
#define SVG_SQUARE   "square"
#define SVG_ROUND    "round"
#define SVG_MITER    "miter"
#define SVG_BEVEL    "bevel"
#define SVG_ONE      "1"
#define SVG_BLACK    "#000000"

#define SVG_BEGIN    "<svg"
#define SVG_END      "</svg>"

#define SVG_WIDTH    " width=\""
#define SVG_HEIGHT   " height=\""
#define SVG_VIEW_BOX " viewBox=\""

#define SVG_X        " x="
#define SVG_Y        " y="

#define SVG_POINTS   " points=\""
#define SVG_D        " d=\""
#define SVG_MOVE     'M'
#define SVG_LINE     'L'
#define SVG_CURVE    'C'

#define SVG_CLASS    " class=\""

#define SVG_ELEMENT_END  "/>"
#define SVG_RPAREN_QUOTE ")\""

#define SVG_TITLE_BEGIN "<title>"
#define SVG_TITLE_END   "</title>"
#define SVG_DESC_BEGIN  "<desc>"
#define SVG_DESC_END    "</desc>"

#define SVG_IMAGE       "<image"
#define SVG_PATH        "<path"
#define SVG_POLYLINE    "<polyline"

#define SVG_CLIP_PATH_BEGIN    "<clipPath"
#define SVG_CLIP_PATH_END      "</clipPath>"
#define SVG_MASK_BEGIN         "<mask"
#define SVG_MASK_END           "</mask>"
#define SVG_DEFS_BEGIN         "<defs>"
#define SVG_DEFS_END           "</defs>"
#define SVG_ID                 " id=\""

#define SVG_PRESERVE_ASPECT " preserveAspectRatio=\""

#define SVG_FILL            " fill=\""
#define SVG_STROKE          " stroke=\""
#define SVG_STROKE_WIDTH    " stroke-width=\""
#define SVG_STROKE_LINECAP  " stroke-linecap=\""
#define SVG_STROKE_LINEJOIN " stroke-linejoin=\""
#define SVG_STROKE_DASHARRAY " stroke-dasharray=\""
#define SVG_STROKE_DASHOFFSET " stroke-dashoffset=\""
#define SVG_STROKE_MITERLIMIT " stroke-miterlimit=\""

#define SVG_OPACITY         " opacity=\""
#define SVG_FILL_OPACITY    " fill-opacity=\""
#define SVG_STROKE_OPACITY  " stroke-opacity=\""

#define SVG_FONT_FAMILY     " font-family=\""
#define SVG_FONT_SIZE       " font-size=\""

#define SVG_FILL_RULE       " fill-rule=\"evenodd\""
#define SVG_CLIP_RULE       " clip-rule=\"evenodd\""
#define SVG_VECTOR_EFFECT   " vector-effect=\"non-scaling-stroke\""

#define SVG_MATRIX    " transform=\"matrix("

private:
    void drawPathData(const QPainterPath& p);

    int _curClipPathId = 0;
    bool _replaceClipPathWithMask = false;
    void defineClipPath(const QPainterPath& clipPath);
    void setClipPath();

public:
    SvgPaintEngine()
        : QPaintEngine(svgEngineFeatures()),
        stateStream(&stateString)
    {
        d_ptr = new SvgPaintEnginePrivate;
    }

    bool begin(QPaintDevice* device) override;
    bool end() override;

    void setElement(const mu::engraving::EngravingItem* element);
    QString omrObjectId(const mu::engraving::EngravingObject* object)
    {
        auto [it, inserted] = _omrObjectIds.try_emplace(object);
        if (inserted) {
            it->second = QString("mscore-p%1-o%2")
                         .arg(static_cast<qulonglong>(_omrPageIndex))
                         .arg(static_cast<qulonglong>(_omrObjectIndex++));
        }
        return it->second;
    }
    void setOmrLabelsEnabled(bool enabled) { _omrLabelsEnabled = enabled; }
    void setOmrPageIndex(size_t pageIndex) { _omrPageIndex = pageIndex; }
    void setOmrCoordinateOffset(qreal x, qreal y)
    {
        _omrCoordinateOffsetX = x;
        _omrCoordinateOffsetY = y;
    }
    void setOmrPageRects(const QRectF& source, const QRectF& exported)
    {
        _omrSourcePageRect = source;
        _omrExportedPageRect = exported;
    }
    void setOmrSpatium(qreal spatium) { _omrSpatium = spatium; }
    void addOmrSystem(const mu::engraving::System* system, size_t pageSystemIndex, size_t scoreSystemIndex);

    void updateState(const QPaintEngineState& state) override;
    void popGroup();

    void drawPath(const QPainterPath& path) override;
    void drawPixmap(const QRectF& r, const QPixmap& pm, const QRectF& sr) override;
    void drawPolygon(const QPointF* points, int pointCount, PolygonDrawMode mode) override;
    void drawImage(const QRectF& r, const QImage& pm, const QRectF& sr, Qt::ImageConversionFlags flags = Qt::AutoColor) override;

    QPaintEngine::Type type() const override { return QPaintEngine::SVG; }

    QSize size() const { return d_func()->size; }
    void setSize(const QSize& size)
    {
        Q_ASSERT(!isActive());
        d_func()->size = size;
    }

    QRectF viewBox() const { return d_func()->viewBox; }
    void setViewBox(const QRectF& viewBox)
    {
        Q_ASSERT(!isActive());
        d_func()->viewBox = viewBox;
    }

    QString documentTitle() const { return d_func()->attributes.title; }
    void setDocumentTitle(const QString& title)
    {
        d_func()->attributes.title = title;
    }

    QString documentDescription() const { return d_func()->attributes.description; }
    void setDocumentDescription(const QString& description)
    {
        d_func()->attributes.description = description;
    }

    QIODevice* outputDevice() const { return d_func()->outputDevice; }
    void setOutputDevice(QIODevice* device)
    {
        Q_ASSERT(!isActive());
        d_func()->outputDevice = device;
    }

    int resolution() { return d_func()->resolution; }
    void setResolution(int resolution)
    {
        Q_ASSERT(!isActive());
        d_func()->resolution = resolution;
    }

    void setReplaceClipPathWithMask(bool v) { _replaceClipPathWithMask = v; }

///////////////////////////////////////////////////////////////////////////////
// UNUSED GRADIENT CODE:
//    void saveLinearGradientBrush(const QGradient *g)
//    {
//        QTextStream str(&d_func()->defs, QIODevice::Append);
//        const QLinearGradient *grad = static_cast<const QLinearGradient*>(g);
//        str << QLatin1String("<linearGradient ");
//        saveGradientUnits(str, g);
//        if (grad) {
//            str << QLatin1String("x1=\"") <<grad->start().x()<< QLatin1String("\" ")
//                << QLatin1String("y1=\"") <<grad->start().y()<< QLatin1String("\" ")
//                << QLatin1String("x2=\"") <<grad->finalStop().x() << QLatin1String("\" ")
//                << QLatin1String("y2=\"") <<grad->finalStop().y() << QLatin1String("\" ");
//        }
//
//        str << QLatin1String("id=\"") << d_func()->generateGradientName() << QLatin1String("\">\n");
//        saveGradientStops(str, g);
//        str << QLatin1String("</linearGradient>") <<endl;
//    }
//    void saveRadialGradientBrush(const QGradient *g)
//    {
//        QTextStream str(&d_func()->defs, QIODevice::Append);
//        const QRadialGradient *grad = static_cast<const QRadialGradient*>(g);
//        str << QLatin1String("<radialGradient ");
//        saveGradientUnits(str, g);
//        if (grad) {
//            str << QLatin1String("cx=\"") <<grad->center().x()<< QLatin1String("\" ")
//                << QLatin1String("cy=\"") <<grad->center().y()<< QLatin1String("\" ")
//                << QLatin1String("r=\"") <<grad->radius() << QLatin1String("\" ")
//                << QLatin1String("fx=\"") <<grad->focalPoint().x() << QLatin1String("\" ")
//                << QLatin1String("fy=\"") <<grad->focalPoint().y() << QLatin1String("\" ");
//        }
//        str << QLatin1String("xml:id=\"") <<d_func()->generateGradientName()<< QLatin1String("\">\n");
//        saveGradientStops(str, g);
//        str << QLatin1String("</radialGradient>") << endl;
//    }
//    void saveConicalGradientBrush(const QGradient *)
//    {
//        LOGW("svg's don't support conical gradients!");
//    }
//
//    void saveGradientStops(QTextStream &str, const QGradient *g) {
//        QGradientStops stops = g->stops();
//
//        if (g->interpolationMode() == QGradient::ColorInterpolation) {
//            bool constantAlpha = true;
//            int alpha = stops.at(0).second.alpha();
//            for (int i = 1; i < stops.size(); ++i)
//                constantAlpha &= (stops.at(i).second.alpha() == alpha);
//
//            if (!constantAlpha) {
//                const qreal spacing = qreal(0.02);
//                QGradientStops newStops;
//                QRgb fromColor = PREMUL(stops.at(0).second.rgba());
//                QRgb toColor;
//                for (int i = 0; i + 1 < stops.size(); ++i) {
//                    int parts = qCeil((stops.at(i + 1).first - stops.at(i).first) / spacing);
//                    newStops.append(stops.at(i));
//                    toColor = PREMUL(stops.at(i + 1).second.rgba());
//
//                    if (parts > 1) {
//                        qreal step = (stops.at(i + 1).first - stops.at(i).first) / parts;
//                        for (int j = 1; j < parts; ++j) {
//                            QRgb color = INV_PREMUL(INTERPOLATE_PIXEL_256(fromColor, 256 - 256 * j / parts, toColor, 256 * j / parts));
//                            newStops.append(QGradientStop(stops.at(i).first + j * step, QColor::fromRgba(color)));
//                        }
//                    }
//                    fromColor = toColor;
//                }
//                newStops.append(stops.back());
//                stops = newStops;
//            }
//        }
//
//        foreach(QGradientStop stop, stops) {
//            QString color =
//                QString::fromLatin1("#%1%2%3")
//                .arg(stop.second.red(), 2, 16, QLatin1Char('0'))
//                .arg(stop.second.green(), 2, 16, QLatin1Char('0'))
//                .arg(stop.second.blue(), 2, 16, QLatin1Char('0'));
//            str << QLatin1String("    <stop offset=\"")<< stop.first << QLatin1String("\" ")
//                << QLatin1String("stop-color=\"") << color << QLatin1String("\" ")
//                << QLatin1String("stop-opacity=\"") << stop.second.alphaF() <<QLatin1String("\" />\n");
//        }
//    }
//
//    void saveGradientUnits(QTextStream &str, const QGradient *gradient)
//    {
//        str << QLatin1String("gradientUnits=\"");
//        if (gradient && gradient->coordinateMode() == QGradient::ObjectBoundingMode)
//            str << QLatin1String("objectBoundingBox");
//        else
//            str << QLatin1String("userSpaceOnUse");
//        str << QLatin1String("\" ");
//    }
// END UNUSED GRADIENT CODE
///////////////////////////////////////////////////////////////////////////////

    inline QTextStream& stream()
    {
        return *d_func()->stream;
    }

    //////////////////////////////
    // SvgPaintEngine::qpenToSVG()
    //////////////////////////////
    const QString qpenToSvg(const QPen& spen)
    {
        QString qs;
        QTextStream qts(&qs);

        QString color, colorOpacity;

        // Set stroke, stroke-dasharray, stroke-dashoffset attributes
        switch (spen.style()) {
        case Qt::NoPen:
            return qs; // Default value for stroke = "none" = Qt::NoPen = NOOP;
            break;

        case Qt::SolidLine:
        case Qt::DashLine:
        case Qt::DotLine:
        case Qt::DashDotLine:
        case Qt::DashDotDotLine:
        case Qt::CustomDashLine: {
            // These values are class variables because they are needed by
            // drawTextItem(). This is the fill color/opacity for text.
            translate_color(spen.color(), &color, &colorOpacity);

            // default stroke="none" is handled by case Qt::NoPen above
            qts << SVG_STROKE << color << SVG_QUOTE;

            // stroke-opacity is seldom used, usually set to default 1
            if (colorOpacity != SVG_ONE) {
                qts << SVG_STROKE_OPACITY << colorOpacity << SVG_QUOTE;
            }

            // If it's a solid line, were done for now
            if (spen.style() == Qt::SolidLine) {
                break;
            }

            // It's a dashed line
            qreal penWidth = spen.width() == 0 ? qreal(1) : spen.widthF();

            QString dashPattern, dashOffset;
            translate_dashPattern(spen.dashPattern(), penWidth, &dashPattern);
            dashOffset = QString::number(spen.dashOffset() * penWidth); // SVG uses absolute offset

            qts << SVG_STROKE_DASHARRAY << dashPattern << SVG_QUOTE;
            qts << SVG_STROKE_DASHOFFSET << dashOffset << SVG_QUOTE;
            break;
        }
        default:
            LOGW("Unsupported pen style");
            break;
        }
        // Set stroke-width attribute, unless it's zero or 1 (default is 1)
        if (spen.widthF() > 0 && spen.widthF() != 1) {
            // Formatting for vertical alignment of elements
            qts.setRealNumberPrecision(2); // with DPI=72 only 2 decimals necessary
            qts.setRealNumberNotation(QTextStream::FixedNotation);
            qts << SVG_STROKE_WIDTH << spen.widthF() << SVG_QUOTE;
            qts.setRealNumberNotation(QTextStream::SmartNotation);
        }
        // Set stroke-linecap attribute
        switch (spen.capStyle()) {
        case Qt::FlatCap:
            // This is the default stroke-linecap value
            //qts << SVG_STROKE_LINECAP << SVG_BUTT << SVG_QUOTE;
            break;
        case Qt::SquareCap:
            qts << SVG_STROKE_LINECAP << SVG_SQUARE << SVG_QUOTE;
            break;
        case Qt::RoundCap:
            qts << SVG_STROKE_LINECAP << SVG_ROUND << SVG_QUOTE;
            break;
        default:
            LOGW("Unhandled cap style");
            break;
        }
        // Set stroke-linejoin, stroke-miterlimit attributes
        switch (spen.joinStyle()) {
        case Qt::MiterJoin:
        case Qt::SvgMiterJoin:
            qts << SVG_STROKE_LINEJOIN << SVG_MITER << SVG_QUOTE
                << SVG_STROKE_MITERLIMIT << spen.miterLimit() << SVG_QUOTE;
            break;
        case Qt::BevelJoin:
            qts << SVG_STROKE_LINEJOIN << SVG_BEVEL << SVG_QUOTE;
            break;
        case Qt::RoundJoin:
            qts << SVG_STROKE_LINEJOIN << SVG_ROUND << SVG_QUOTE;
            break;
        default:
            LOGW("Unhandled join style");
            break;
        }
        // An uncommon, possibly non-existent in MuseScore, effect
        if (spen.isCosmetic()) {
            qts << SVG_VECTOR_EFFECT;
        }

        return qs;
    }

    /////////////////////////////////
    // SvgPaintEngine::qbrushToSVG()
    /////////////////////////////////
    const QString  qbrushToSvg(const QBrush& sbrush)
    {
        QString qs;
        QTextStream qts(&qs);

        QString color, colorOpacity;

        switch (sbrush.style()) {
        case Qt::SolidPattern:
            translate_color(sbrush.color(), &color, &colorOpacity);

            // Default fill color is black
            if (color != SVG_BLACK) {
                qts << SVG_FILL << color << SVG_QUOTE;
            }

            // Default fill-opacity is 100%
            if (colorOpacity != SVG_ONE) {
                qts << SVG_FILL_OPACITY << colorOpacity << SVG_QUOTE;
            }

            break;

        case Qt::NoBrush:
            qts << SVG_FILL << SVG_NONE << SVG_QUOTE;
            break;

///////////////////////////////////////////////////////////////////////////////
// OLD GRADIENT CODE: MuseScore does not support gradients (yet)
//
//      case Qt::LinearGradientPattern:
//          saveLinearGradientBrush(sbrush.gradient());
//          d_func()->attributes.fill = QString::fromLatin1("url(#%1)").arg(d_func()->currentGradientName);
//          d_func()->attributes.fillOpacity = QString();
//          stateStream << QLatin1String("fill=\"url(#") << d_func()->currentGradientName << QLatin1String(")\" ");
//          break;
//      case Qt::RadialGradientPattern:
//          saveRadialGradientBrush(sbrush.gradient());
//          d_func()->attributes.fill = QString::fromLatin1("url(#%1)").arg(d_func()->currentGradientName);
//          d_func()->attributes.fillOpacity = QString();
//          stateStream << QLatin1String("fill=\"url(#") << d_func()->currentGradientName << QLatin1String(")\" ");
//          break;
//      case Qt::ConicalGradientPattern:
//          saveConicalGradientBrush(sbrush.gradient());
//          d_func()->attributes.fill = QString::fromLatin1("url(#%1)").arg(d_func()->currentGradientName);
//          d_func()->attributes.fillOpacity = QString();
//          stateStream << QLatin1String("fill=\"url(#") << d_func()->currentGradientName << QLatin1String(")\" ");
//          break;
//      case Qt::NoBrush:
//          stateStream << QLatin1String("fill=\"none\" ");
//          d_func()->attributes.fill = QLatin1String("none");
//          d_func()->attributes.fillOpacity = QString();
//          return;
//          break;
///////////////////////////////////////////////////////////////////////////////

        default:
            break;
        }
        return qs;
    }

///////////////////////////////////////////////////////////////////////////////
// THIS FUNCTION IS NEVER USED and in the future should probably be replaced by
// a drawTextItem() override instead
//
//    void qfontToSvg(const QFont &sfont)
//    {
//        Q_D(SvgPaintEngine);
//
//        d->font = sfont;
//
//        if (d->font.pixelSize() == -1)
//            d->attributes.font_size = QString::number(d->font.pointSizeF() * d->resolution / 72);
//        else
//            d->attributes.font_size = QString::number(d->font.pixelSize());
//
//        int svgWeight = d->font.weight();
//        switch (svgWeight) {
//        case QFont::Light:
//            svgWeight = 100;
//            break;
//        case QFont::Normal:
//            svgWeight = 400;
//            break;
//        case QFont::Bold:
//            svgWeight = 700;
//            break;
//        default:
//            svgWeight *= 10;
//        }
//
//        d->attributes.font_weight = QString::number(svgWeight);
//        d->attributes.font_family = d->font.family();
//        d->attributes.font_style = d->font.italic() ? QLatin1String("italic") : QLatin1String("normal");
//
//        stateStream << "font-family=\"" << d->attributes.font_family << "\" "
//                       "font-size=\"" << d->attributes.font_size << "\" "
//                       "font-weight=\"" << d->attributes.font_weight << "\" "
//                       "font-style=\"" << d->attributes.font_style << "\" "
//                    << endl;
//    }
///////////////////////////////////////////////////////////////////////////////
};

class SvgGeneratorPrivate
{
public:
    SvgPaintEngine* engine;

    uint owns_iodevice : 1;
    QString fileName;
};

/*!
    \class SvgGenerator
    \ingroup painting
    \since 4.3
    \brief The SvgGenerator class provides a paint device that is used to create SVG drawings.
    \reentrant

    This paint device represents a Scalable Vector Graphics (SVG) drawing. Like QPrinter, it is
    designed as a write-only device that generates output in a specific format.

    To write an SVG file, you first need to configure the output by setting the \l fileName
    or \l outputDevice properties. It is usually necessary to specify the size of the drawing
    by setting the \l size property, and in some cases where the drawing will be included in
    another, the \l viewBox property also needs to be set.

    \snippet examples/painting/svggenerator/window.cpp configure SVG generator

    Other meta-data can be specified by setting the \a title, \a description and \a resolution
    properties.

    As with other QPaintDevice subclasses, a QPainter object is used to paint onto an instance
    of this class:

    \snippet examples/painting/svggenerator/window.cpp begin painting
    \dots
    \snippet examples/painting/svggenerator/window.cpp end painting

    Painting is performed in the same way as for any other paint device. However,
    it is necessary to use the QPainter::begin() and \l{QPainter::}{end()} to
    explicitly begin and end painting on the device.

    The \l{SVG Generator Example} shows how the same painting commands can be used
    for painting a widget and writing an SVG file.

    \sa SvgRenderer, SvgWidget, {About SVG}
*/

/*!
    Constructs a new generator.
*/
SvgGenerator::SvgGenerator()
    : d_ptr(new SvgGeneratorPrivate)
{
    Q_D(SvgGenerator);

    d->engine = new SvgPaintEngine;
    d->owns_iodevice = false;
}

/*!
    Destroys the generator.
*/
SvgGenerator::~SvgGenerator()
{
    Q_D(SvgGenerator);
    if (d->owns_iodevice) {
        delete d->engine->outputDevice();
    }
    delete d->engine;
}

/*!
    \property SvgGenerator::title
    \brief the title of the generated SVG drawing
    \since 4.5
    \sa description
*/
QString SvgGenerator::title() const
{
    Q_D(const SvgGenerator);

    return d->engine->documentTitle();
}

void SvgGenerator::setTitle(const QString& title)
{
    Q_D(SvgGenerator);

    d->engine->setDocumentTitle(title);
}

/*!
    \property SvgGenerator::description
    \brief the description of the generated SVG drawing
    \since 4.5
    \sa title
*/
QString SvgGenerator::description() const
{
    Q_D(const SvgGenerator);

    return d->engine->documentDescription();
}

void SvgGenerator::setDescription(const QString& description)
{
    Q_D(SvgGenerator);

    d->engine->setDocumentDescription(description);
}

/*!
    \property SvgGenerator::size
    \brief the size of the generated SVG drawing
    \since 4.5

    By default this property is set to \c{QSize(-1, -1)}, which
    indicates that the generator should not output the width and
    height attributes of the \c<svg> element.

    \note It is not possible to change this property while a
    QPainter is active on the generator.

    \sa viewBox, resolution
*/
QSize SvgGenerator::size() const
{
    Q_D(const SvgGenerator);
    return d->engine->size();
}

void SvgGenerator::setSize(const QSize& size)
{
    Q_D(SvgGenerator);
    if (d->engine->isActive()) {
        LOGW("SvgGenerator::setSize(), cannot set size while SVG is being generated");
        return;
    }
    d->engine->setSize(size);
}

/*!
    \property SvgGenerator::viewBox
    \brief the viewBox of the generated SVG drawing
    \since 4.5

    By default this property is set to \c{QRect(0, 0, -1, -1)}, which
    indicates that the generator should not output the viewBox attribute
    of the \c<svg> element.

    \note It is not possible to change this property while a
    QPainter is active on the generator.

    \sa viewBox(), size, resolution
*/
QRectF SvgGenerator::viewBoxF() const
{
    Q_D(const SvgGenerator);
    return d->engine->viewBox();
}

/*!
    \since 4.5

    Returns viewBoxF().toRect().

    \sa viewBoxF()
*/
QRect SvgGenerator::viewBox() const
{
    Q_D(const SvgGenerator);
    return d->engine->viewBox().toRect();
}

void SvgGenerator::setViewBox(const QRectF& viewBox)
{
    Q_D(SvgGenerator);
    if (d->engine->isActive()) {
        LOGW("SvgGenerator::setViewBox(), cannot set viewBox while SVG is being generated");
        return;
    }
    d->engine->setViewBox(viewBox);
}

void SvgGenerator::setViewBox(const QRect& viewBox)
{
    setViewBox(QRectF(viewBox));
}

/*!
    \property SvgGenerator::fileName
    \brief the target filename for the generated SVG drawing
    \since 4.5

    \sa outputDevice
*/
QString SvgGenerator::fileName() const
{
    Q_D(const SvgGenerator);
    return d->fileName;
}

void SvgGenerator::setFileName(const QString& fileName)
{
    Q_D(SvgGenerator);
    if (d->engine->isActive()) {
        LOGW("SvgGenerator::setFileName(), cannot set file name while SVG is being generated");
        return;
    }

    if (d->owns_iodevice) {
        delete d->engine->outputDevice();
    }

    d->owns_iodevice = true;

    d->fileName = fileName;
    QFile* file = new QFile(fileName);
    d->engine->setOutputDevice(file);
}

/*!
    \property SvgGenerator::outputDevice
    \brief the output device for the generated SVG drawing
    \since 4.5

    If both output device and file name are specified, the output device
    will have precedence.

    \sa fileName
*/
QIODevice* SvgGenerator::outputDevice() const
{
    Q_D(const SvgGenerator);
    return d->engine->outputDevice();
}

void SvgGenerator::setOutputDevice(QIODevice* outputDevice)
{
    Q_D(SvgGenerator);
    if (d->engine->isActive()) {
        LOGW("SvgGenerator::setOutputDevice(), cannot set output device while SVG is being generated");
        return;
    }
    d->owns_iodevice = false;
    d->engine->setOutputDevice(outputDevice);
    d->fileName = QString();
}

/*!
    \property SvgGenerator::resolution
    \brief the resolution of the generated output
    \since 4.5

    The resolution is specified in dots per inch, and is used to
    calculate the physical size of an SVG drawing.

    \sa size, viewBox
*/
int SvgGenerator::resolution() const
{
    Q_D(const SvgGenerator);
    return d->engine->resolution();
}

void SvgGenerator::setResolution(int dpi)
{
    Q_D(SvgGenerator);
    d->engine->setResolution(dpi);
}

/*!
    Returns the paint engine used to render graphics to be converted to SVG
    format information.
*/
QPaintEngine* SvgGenerator::paintEngine() const
{
    Q_D(const SvgGenerator);
    return d->engine;
}

/*!
    \reimp
*/
int SvgGenerator::metric(QPaintDevice::PaintDeviceMetric metric) const
{
    Q_D(const SvgGenerator);
    switch (metric) {
    case QPaintDevice::PdmDepth:
        return 32;
    case QPaintDevice::PdmWidth:
        return d->engine->size().width();
    case QPaintDevice::PdmHeight:
        return d->engine->size().height();
    case QPaintDevice::PdmDpiX:
        return d->engine->resolution();
    case QPaintDevice::PdmDpiY:
        return d->engine->resolution();
    case QPaintDevice::PdmHeightMM:
        return qRound(d->engine->size().height() / mu::engraving::DPMM);
    case QPaintDevice::PdmWidthMM:
        return qRound(d->engine->size().width() / mu::engraving::DPMM);
    case QPaintDevice::PdmNumColors:
        return 0xffffffff;
    case QPaintDevice::PdmPhysicalDpiX:
        return d->engine->resolution();
    case QPaintDevice::PdmPhysicalDpiY:
        return d->engine->resolution();
    case QPaintDevice::PdmDevicePixelRatio:
    case QPaintDevice::PdmDevicePixelRatioScaled:
        return 1;
    default:
        LOGW("SvgGenerator::metric(), unhandled metric %d\n", metric);
        break;
    }
    return 0;
}

/*!
    setElement() function
    Sets the _element variable in SvgPaintEngine.
    Called by saveSVG() in mscore/file.cpp.
*/
void SvgGenerator::setElement(const mu::engraving::EngravingItem* e)
{
    static_cast<SvgPaintEngine*>(paintEngine())->setElement(e);
}

void SvgGenerator::setOmrLabelsEnabled(bool enabled)
{
    static_cast<SvgPaintEngine*>(paintEngine())->setOmrLabelsEnabled(enabled);
}

void SvgGenerator::setOmrPageIndex(size_t pageIndex)
{
    static_cast<SvgPaintEngine*>(paintEngine())->setOmrPageIndex(pageIndex);
}

void SvgGenerator::setOmrCoordinateOffset(qreal x, qreal y)
{
    static_cast<SvgPaintEngine*>(paintEngine())->setOmrCoordinateOffset(x, y);
}

void SvgGenerator::setOmrPageRects(qreal sourceX, qreal sourceY, qreal sourceWidth, qreal sourceHeight,
                                   qreal exportedX, qreal exportedY, qreal exportedWidth, qreal exportedHeight)
{
    static_cast<SvgPaintEngine*>(paintEngine())->setOmrPageRects(
        QRectF(sourceX, sourceY, sourceWidth, sourceHeight), QRectF(exportedX, exportedY, exportedWidth, exportedHeight));
}

void SvgGenerator::setOmrSpatium(qreal spatium)
{
    static_cast<SvgPaintEngine*>(paintEngine())->setOmrSpatium(spatium);
}

void SvgGenerator::addOmrSystem(const mu::engraving::System* system, size_t pageSystemIndex, size_t scoreSystemIndex)
{
    static_cast<SvgPaintEngine*>(paintEngine())->addOmrSystem(system, pageSystemIndex, scoreSystemIndex);
}

void SvgGenerator::setReplaceClipPathWithMask(bool v)
{
    static_cast<SvgPaintEngine*>(paintEngine())->setReplaceClipPathWithMask(v);
}

/*****************************************************************************
 * class SvgPaintEngine
 */

bool SvgPaintEngine::begin(QPaintDevice*)
{
    Q_D(SvgPaintEngine);

    // Check for errors
    if (!d->outputDevice) {
        LOGW("SvgPaintEngine::begin(), no output device");
        return false;
    }
    if (!d->outputDevice->isOpen()) {
        if (!d->outputDevice->open(QIODevice::WriteOnly | QIODevice::Text)) {
            LOGW("SvgPaintEngine::begin(), could not open output device: '%s'",
                 qPrintable(d->outputDevice->errorString()));
            return false;
        }
    } else if (!d->outputDevice->isWritable()) {
        LOGW("SvgPaintEngine::begin(), could not write to read-only output device: '%s'",
             qPrintable(d->outputDevice->errorString()));
        return false;
    }

    // Stream the headers
    d->stream = new QTextStream(&d->header);
    stream() << "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>" << Qt::endl << SVG_BEGIN;
    if (d->viewBox.isValid()) {
        // viewBox has floating point values, size width/height is integer
        stream() << SVG_WIDTH << d->viewBox.width() / mu::engraving::DPMM << SVG_MM << SVG_QUOTE
                 << SVG_HEIGHT << d->viewBox.height() / mu::engraving::DPMM << SVG_MM << SVG_QUOTE;

        stream() << SVG_VIEW_BOX << d->viewBox.left()
                 << SVG_SPACE << d->viewBox.top()
                 << SVG_SPACE << d->viewBox.width()
                 << SVG_SPACE << d->viewBox.height() << SVG_QUOTE << Qt::endl;
    }
    stream() << " xmlns=\"http://www.w3.org/2000/svg\""
                " xmlns:xlink=\"http://www.w3.org/1999/xlink\""
                " version=\"1.2\" baseProfile=\"full\">" << Qt::endl;
    if (!d->attributes.title.isEmpty()) {
        stream() << SVG_TITLE_BEGIN << d->attributes.title.toHtmlEscaped() << SVG_TITLE_END << Qt::endl;
    }
    if (!d->attributes.description.isEmpty()) {
        stream() << SVG_DESC_BEGIN << d->attributes.description.toHtmlEscaped() << SVG_DESC_END << Qt::endl;
    }

// <defs> is currently empty. It's necessary for gradients.
//    d->stream->setString(&d->defs);
//    *d->stream << "<defs>\n";

    // Point the stream at the body string, for other functions to populate
    d->stream->setString(&d->body);
    if (_omrLabelsEnabled) {
        stream() << "<metadata id=\"musescore-omr-labels\""
                 << " data-schema=\"org.musescore.omr.svg-labels\""
                 << " data-version=\"1.0\""
                 << " data-page-index=\"" << _omrPageIndex << "\""
                 << " data-units=\"svg-page-units\""
                 << " data-units-per-mm=\"" << omrReal(mu::engraving::DPMM) << "\""
                 << " data-spatium=\"" << omrReal(_omrSpatium) << "\""
                 << " data-source-page-bbox=\"" << omrReal(_omrSourcePageRect.x()) << SVG_SPACE << omrReal(_omrSourcePageRect.y())
                 << SVG_SPACE << omrReal(_omrSourcePageRect.width()) << SVG_SPACE << omrReal(_omrSourcePageRect.height()) << "\""
                 << " data-exported-page-bbox=\"" << omrReal(_omrExportedPageRect.x()) << SVG_SPACE << omrReal(_omrExportedPageRect.y())
                 << SVG_SPACE << omrReal(_omrExportedPageRect.width()) << SVG_SPACE << omrReal(_omrExportedPageRect.height()) << "\"/>"
                 << Qt::endl;
    }
    return true;
}

bool SvgPaintEngine::end()
{
    Q_D(SvgPaintEngine);

    if (_omrGroupOpen) {
        stream() << "</g>" << Qt::endl;
        _omrGroupOpen = false;
    }

// <defs> is currently empty
//    d->stream->setString(&d->defs);
//    stream() << "</defs>\n";

    // Point the stream at the real output device (the .svg file)
    d->stream->setDevice(d->outputDevice);
    d->stream->setEncoding(QStringConverter::Utf8);

    // Stream our strings out to the device, in order
    stream() << d->header;
//    stream() << d->defs;
    stream() << d->body;
    stream() << SVG_END << Qt::endl;

    delete d->stream;
    return true;
}

void SvgPaintEngine::setElement(const mu::engraving::EngravingItem* element)
{
    if (_omrGroupOpen) {
        stream() << "</g>" << Qt::endl;
        _omrGroupOpen = false;
    }

    _element = element;
    if (!_omrLabelsEnabled || !_element) {
        return;
    }

    const QString typeName = QString::fromUtf8(_element->typeName()).toHtmlEscaped();
    auto bbox = _element->pageBoundingRect();
    bbox.translate(_omrCoordinateOffsetX, _omrCoordinateOffsetY);
    auto collisionShape = _element->shape();
    collisionShape.translate(_element->pagePos());
    collisionShape.translate(mu::engraving::PointF(_omrCoordinateOffsetX, _omrCoordinateOffsetY));
    const auto collisionBBox = collisionShape.bbox();
    const QString renderId = QString("mscore-p%1-r%2")
                             .arg(static_cast<qulonglong>(_omrPageIndex))
                             .arg(static_cast<qulonglong>(_omrRenderIndex++));
    const QString objectId = omrObjectId(_element);

    stream() << "<g id=\"" << renderId << "\""
             << " class=\"mscore-omr-element " << typeName << "\""
             << " data-omr-type=\"" << typeName << "\""
             << " data-omr-page=\"" << _omrPageIndex << "\""
             << " data-omr-render-index=\"" << (_omrRenderIndex - 1) << "\""
             << " data-omr-object-id=\"" << objectId << "\""
             << " data-omr-subtype=\"" << _element->subtype() << "\""
             << " data-omr-tick=\"" << _element->tick().ticks() << "\""
             << " data-omr-bbox=\"" << omrReal(bbox.x()) << SVG_SPACE << omrReal(bbox.y()) << SVG_SPACE
             << omrReal(bbox.width()) << SVG_SPACE << omrReal(bbox.height()) << "\""
             << " data-omr-collision-bbox=\"" << omrReal(collisionBBox.x()) << SVG_SPACE << omrReal(collisionBBox.y()) << SVG_SPACE
             << omrReal(collisionBBox.width()) << SVG_SPACE << omrReal(collisionBBox.height()) << "\""
             << " data-omr-collision-shape=\"";

    bool firstShapeRect = true;
    for (const mu::engraving::ShapeElement& rect : collisionShape.elements()) {
        if (!firstShapeRect) {
            stream() << ";";
        }
        firstShapeRect = false;
        stream() << omrReal(rect.x()) << SVG_COMMA << omrReal(rect.y()) << SVG_COMMA << omrReal(rect.width()) << SVG_COMMA
                 << omrReal(rect.height())
                 << SVG_COMMA << (rect.ignoreForLayout() ? 1 : 0);
    }
    stream() << "\"";

    const mu::engraving::EngravingObject* ancestor = _element;
    while (ancestor && !ancestor->isSystem()) {
        ancestor = ancestor->parent();
    }
    if (ancestor) {
        const mu::engraving::System* system = mu::engraving::toSystem(ancestor);
        const auto& pageSystems = system->page()->systems();
        const auto systemIt = std::find(pageSystems.cbegin(), pageSystems.cend(), system);
        stream() << " data-omr-system=\"" << std::distance(pageSystems.cbegin(), systemIt) << "\"";
    }

    ancestor = _element;
    while (ancestor && !ancestor->isMeasureBase()) {
        ancestor = ancestor->parent();
    }
    if (ancestor && ancestor->isMeasure()) {
        stream() << " data-omr-measure=\"" << mu::engraving::toMeasureBase(ancestor)->measureIndex() << "\"";
    }

    if (_element->hasStaff()) {
        const mu::engraving::ChordRest* chordRest = nullptr;
        const mu::engraving::EngravingObject* owner = _element;
        while (owner && !owner->isChordRest()) {
            owner = owner->parent();
        }
        if (owner) {
            chordRest = mu::engraving::toChordRest(owner);
        }
        const auto paintedStaff = chordRest ? chordRest->vStaffIdx() : _element->vStaffIdx();
        stream() << " data-omr-staff=\"" << _element->staffIdx() << "\""
                 << " data-omr-logical-staff=\"" << _element->staffIdx() << "\""
                 << " data-omr-painted-staff=\"" << paintedStaff << "\""
                 << " data-omr-staff-move=\"" << (static_cast<int>(paintedStaff) - static_cast<int>(_element->staffIdx())) << "\""
                 << " data-omr-track=\"" << _element->track() << "\""
                 << " data-omr-voice=\"" << static_cast<int>(_element->voice()) << "\"";
    }

    if (_element->score()) {
        const mu::engraving::EID eid = _element->eid();
        if (eid.isValid()) {
            stream() << " data-omr-source-id=\""
                     << QString::fromStdString(eid.toStdString()).toHtmlEscaped() << "\"";
        }
    }

    if (_element->isStaffLines()) {
        const mu::engraving::StaffLines* staffLines = mu::engraving::toStaffLines(_element);
        const auto origin = staffLines->pagePos();
        stream() << " data-omr-staff-line-width=\"" << omrReal(staffLines->lw()) << "\""
                 << " data-omr-staff-lines=\"";
        bool first = true;
        for (const auto& line : staffLines->lines()) {
            if (!first) {
                stream() << ";";
            }
            first = false;
            stream() << omrReal(line.p1().x() + origin.x() + _omrCoordinateOffsetX) << SVG_COMMA
                     << omrReal(line.p1().y() + origin.y() + _omrCoordinateOffsetY) << SVG_COMMA
                     << omrReal(line.p2().x() + origin.x() + _omrCoordinateOffsetX) << SVG_COMMA
                     << omrReal(line.p2().y() + origin.y() + _omrCoordinateOffsetY);
        }
        stream() << "\"";
    } else if (_element->isNote()) {
        const mu::engraving::Note* note = mu::engraving::toNote(_element);
        stream() << " data-omr-note-staff-position=\"" << note->line() << "\"";
    } else if (_element->isLedgerLine()) {
        const mu::engraving::Chord* chord = mu::engraving::toLedgerLine(_element)->chord();
        if (chord) {
            stream() << " data-omr-owner-object-id=\"" << omrObjectId(chord) << "\"";
            const mu::engraving::EID chordEid = chord->eid();
            if (chordEid.isValid()) {
                stream() << " data-omr-owner-source-id=\""
                         << QString::fromStdString(chordEid.toStdString()).toHtmlEscaped() << "\"";
            }
        }
    } else if (_element->isBarLine()) {
        const mu::engraving::BarLine* barLine = mu::engraving::toBarLine(_element);
        stream() << " data-omr-barline-type=\"" << static_cast<int>(barLine->barLineType()) << "\""
                 << " data-omr-barline-span-staff=\"" << (barLine->spanStaff() ? 1 : 0) << "\""
                 << " data-omr-barline-span-from=\"" << barLine->spanFrom() << "\""
                 << " data-omr-barline-span-to=\"" << barLine->spanTo() << "\"";
    }

    stream() << ">" << Qt::endl;
    _omrGroupOpen = true;
}

void SvgPaintEngine::addOmrSystem(const mu::engraving::System* system, size_t pageSystemIndex, size_t scoreSystemIndex)
{
    if (!_omrLabelsEnabled || !system) {
        return;
    }

    auto systemRect = system->pageBoundingRect();
    systemRect.translate(_omrCoordinateOffsetX, _omrCoordinateOffsetY);
    const auto position = system->pagePos();
    const mu::engraving::Measure* firstMeasure = system->firstMeasure();
    const mu::engraving::Measure* lastMeasure = system->lastMeasure();
    const qreal fullY = position.y() - system->minTop() + _omrCoordinateOffsetY;
    const qreal fullHeight = system->height() + system->minTop() + system->minBottom();

    auto staffCoreRect = [this](const mu::engraving::Measure* measure, size_t staffIndex) -> QRectF {
        if (!measure || staffIndex >= measure->mstaves().size()) {
            return QRectF();
        }
        const mu::engraving::StaffLines* staffLines = measure->staffLines(staffIndex);
        if (!staffLines || staffLines->lines().empty()) {
            return QRectF();
        }
        const auto origin = staffLines->pagePos();
        qreal left = std::numeric_limits<qreal>::max();
        qreal right = std::numeric_limits<qreal>::lowest();
        qreal top = std::numeric_limits<qreal>::max();
        qreal bottom = std::numeric_limits<qreal>::lowest();
        for (const auto& line : staffLines->lines()) {
            left = std::min(left, std::min(line.p1().x(), line.p2().x()) + origin.x() + _omrCoordinateOffsetX);
            right = std::max(right, std::max(line.p1().x(), line.p2().x()) + origin.x() + _omrCoordinateOffsetX);
            top = std::min(top, std::min(line.p1().y(), line.p2().y()) + origin.y() + _omrCoordinateOffsetY);
            bottom = std::max(bottom, std::max(line.p1().y(), line.p2().y()) + origin.y() + _omrCoordinateOffsetY);
        }
        return QRectF(left, top, right - left, bottom - top);
    };

    QRectF staffCore;
    bool hasStaffCore = false;
    if (firstMeasure && lastMeasure) {
        for (const mu::engraving::MeasureBase* measureBase : system->measures()) {
            if (!measureBase->isMeasure()) {
                continue;
            }
            const mu::engraving::Measure* measure = mu::engraving::toMeasure(measureBase);
            for (size_t staffIndex = 0; staffIndex < system->staves().size(); ++staffIndex) {
                if (!system->staff(staffIndex)->show()) {
                    continue;
                }
                const QRectF rect = staffCoreRect(measure, staffIndex);
                if (!rect.isValid() && rect.width() == 0.0 && rect.height() == 0.0) {
                    continue;
                }
                staffCore = hasStaffCore ? staffCore.united(rect) : rect;
                hasStaffCore = true;
            }
        }
    }

    std::optional<qreal> braceX;
    std::optional<qreal> bracketLeftX;
    for (const mu::engraving::Bracket* bracket : system->brackets()) {
        if (!bracket || !bracket->visible()) {
            continue;
        }
        auto rect = bracket->pageBoundingRect();
        rect.translate(_omrCoordinateOffsetX, _omrCoordinateOffsetY);
        bracketLeftX = bracketLeftX ? std::min(*bracketLeftX, rect.left()) : rect.left();
        if (bracket->bracketType() == mu::engraving::BracketType::BRACE) {
            braceX = braceX ? std::min(*braceX, rect.left()) : rect.left();
        }
    }

    auto barlineCenterX = [this](const mu::engraving::BarLine* barline) -> std::optional<qreal> {
        if (!barline || !barline->visible()) {
            return std::nullopt;
        }
        auto rect = barline->pageBoundingRect();
        rect.translate(_omrCoordinateOffsetX, _omrCoordinateOffsetY);
        return rect.center().x();
    };
    const std::optional<qreal> initialBarlineX = firstMeasure ? barlineCenterX(firstMeasure->startBarLine()) : std::nullopt;
    const std::optional<qreal> terminalBarlineX = lastMeasure ? barlineCenterX(lastMeasure->endBarLine()) : std::nullopt;
    std::optional<qreal> staffLineLeftX;
    std::optional<qreal> staffLineRightX;
    if (hasStaffCore) {
        staffLineLeftX = staffCore.left();
        staffLineRightX = staffCore.right();
        const qreal semanticLeft = braceX.value_or(initialBarlineX.value_or(staffCore.left()));
        const qreal semanticRight = terminalBarlineX.value_or(staffCore.right());
        staffCore.setLeft(semanticLeft);
        staffCore.setRight(semanticRight);
    }

    stream() << "<g id=\"mscore-p" << _omrPageIndex << "-system-" << pageSystemIndex << "\""
             << " class=\"mscore-omr-system\""
             << " data-omr-page=\"" << _omrPageIndex << "\""
             << " data-omr-page-system-index=\"" << pageSystemIndex << "\""
             << " data-omr-score-system-index=\"" << scoreSystemIndex << "\""
             << " data-omr-bbox=\"" << omrReal(systemRect.x()) << SVG_SPACE << omrReal(systemRect.y()) << SVG_SPACE
             << omrReal(systemRect.width()) << SVG_SPACE << omrReal(systemRect.height()) << "\""
             << " data-omr-full-bbox=\"" << omrReal(position.x() + _omrCoordinateOffsetX) << SVG_SPACE << omrReal(fullY)
             << SVG_SPACE << omrReal(system->width()) << SVG_SPACE << omrReal(fullHeight) << "\"";
    if (firstMeasure && lastMeasure) {
        stream() << " data-omr-start-tick=\"" << firstMeasure->tick().ticks() << "\""
                 << " data-omr-end-tick=\"" << system->endTick().ticks() << "\""
                 << " data-omr-first-measure=\"" << firstMeasure->measureIndex() << "\""
                 << " data-omr-last-measure=\"" << lastMeasure->measureIndex() << "\"";
    }
    if (hasStaffCore) {
        stream() << " data-omr-staff-core-bbox=\"" << omrReal(staffCore.x()) << SVG_SPACE << omrReal(staffCore.y())
                 << SVG_SPACE << omrReal(staffCore.width()) << SVG_SPACE << omrReal(staffCore.height()) << "\""
                 << " data-omr-staff-line-left-x=\"" << omrReal(*staffLineLeftX) << "\""
                 << " data-omr-staff-line-right-x=\"" << omrReal(*staffLineRightX) << "\"";
    }
    if (bracketLeftX) {
        stream() << " data-omr-bracket-left-x=\"" << omrReal(*bracketLeftX) << "\"";
    }
    if (braceX) {
        stream() << " data-omr-brace-x=\"" << omrReal(*braceX) << "\"";
    }
    if (initialBarlineX) {
        stream() << " data-omr-initial-barline-x=\"" << omrReal(*initialBarlineX) << "\"";
    }
    if (terminalBarlineX) {
        stream() << " data-omr-terminal-barline-x=\"" << omrReal(*terminalBarlineX) << "\"";
    }
    stream() << " data-omr-staves=\"";

    bool firstStaff = true;
    for (size_t staffIndex = 0; staffIndex < system->staves().size(); ++staffIndex) {
        const mu::engraving::SysStaff* staff = system->staff(staffIndex);
        if (!firstStaff) {
            stream() << ";";
        }
        firstStaff = false;
        const auto& staffRect = staff->bbox();
        stream() << staffIndex << SVG_COMMA << (staff->show() ? 1 : 0) << SVG_COMMA
                 << omrReal(staffRect.x() + position.x() + _omrCoordinateOffsetX) << SVG_COMMA
                 << omrReal(staffRect.y() + staff->yOffset() + position.y() + _omrCoordinateOffsetY) << SVG_COMMA
                 << omrReal(staffRect.width()) << SVG_COMMA << omrReal(staffRect.height());
    }
    stream() << "\"></g>" << Qt::endl;

    for (const mu::engraving::MeasureBase* measureBase : system->measures()) {
        if (!measureBase->isMeasure()) {
            continue;
        }
        const mu::engraving::Measure* measure = mu::engraving::toMeasure(measureBase);
        QRectF measureCore;
        bool hasMeasureCore = false;
        QString staffRegions;
        for (size_t staffIndex = 0; staffIndex < system->staves().size(); ++staffIndex) {
            const QRectF rect = staffCoreRect(measure, staffIndex);
            if (!rect.isValid() && rect.width() == 0.0 && rect.height() == 0.0) {
                continue;
            }
            if (!staffRegions.isEmpty()) {
                staffRegions += ";";
            }
            staffRegions += QString("%1,%2,%3,%4,%5,%6")
                            .arg(staffIndex)
                            .arg(system->staff(staffIndex)->show() ? 1 : 0)
                            .arg(omrReal(rect.x()))
                            .arg(omrReal(rect.y()))
                            .arg(omrReal(rect.width()))
                            .arg(omrReal(rect.height()));
            measureCore = hasMeasureCore ? measureCore.united(rect) : rect;
            hasMeasureCore = true;
        }
        stream() << "<g id=\"mscore-p" << _omrPageIndex << "-measure-" << measure->measureIndex() << "\""
                 << " class=\"mscore-omr-measure\""
                 << " data-omr-page=\"" << _omrPageIndex << "\""
                 << " data-omr-system=\"" << pageSystemIndex << "\""
                 << " data-omr-measure=\"" << measure->measureIndex() << "\""
                 << " data-omr-start-tick=\"" << measure->tick().ticks() << "\""
                 << " data-omr-end-tick=\"" << measure->endTick().ticks() << "\""
                 << " data-omr-end-barline-type=\"" << static_cast<int>(measure->endBarLineType()) << "\"";
        if (hasMeasureCore) {
            stream() << " data-omr-staff-core-bbox=\"" << omrReal(measureCore.x()) << SVG_SPACE << omrReal(measureCore.y())
                     << SVG_SPACE << omrReal(measureCore.width()) << SVG_SPACE << omrReal(measureCore.height()) << "\"";
        }
        stream() << " data-omr-staves=\"" << staffRegions << "\"></g>" << Qt::endl;
    }
}

void SvgPaintEngine::drawPixmap(const QRectF& r, const QPixmap& pm,
                                const QRectF& sr)
{
    drawImage(r, pm.toImage(), sr);
}

void SvgPaintEngine::drawImage(const QRectF& r, const QImage& image,
                               const QRectF& sr, Qt::ImageConversionFlags flags)
{
    Q_UNUSED(sr);
    Q_UNUSED(flags);

    QByteArray data;
    QBuffer buffer(&data);

    buffer.open(QBuffer::ReadWrite);
    image.save(&buffer, "PNG");
    buffer.close();

    // check whether we can just use the original raster image
    // to reduce the resulting file size
    if (_element && _element->isImage()) {
        static const QList<QString> allowedImageTypes {
            "image/jpeg",
            "image/png"
        };

        const mu::engraving::Image* img = mu::engraving::toImage(_element);
        const mu::engraving::ImageStoreItem* storeItem = img->storeItem(); // holds the original image file content
        if (img->imageType() == mu::engraving::ImageType::RASTER && storeItem) {
            const muse::ByteArray& imgBa = storeItem->buffer();
            QByteArray imgData = imgBa.toQByteArrayNoCopy();
            const QMimeType type = QMimeDatabase().mimeTypeForData(imgData);
            if (type.isValid() && allowedImageTypes.contains(type.name())
                && imgData.size() < data.size()) {
                // this really can save space, save the original image
                writeImage(r, imgData, type.name());
                return;
            }
        }
    }

    writeImage(r, data, "image/png");
}

void SvgPaintEngine::writeImage(const QRectF& r, const QByteArray& imageData, const QString& mimeFormat)
{
    stream() << SVG_IMAGE << stateString
             << SVG_X << SVG_QUOTE << r.x() + _dx << SVG_QUOTE
             << SVG_Y << SVG_QUOTE << r.y() + _dy << SVG_QUOTE
             << SVG_WIDTH << r.width() << SVG_QUOTE
             << SVG_HEIGHT << r.height() << SVG_QUOTE
             << SVG_PRESERVE_ASPECT << SVG_NONE << SVG_QUOTE;

    stream() << " xlink:href=\"data:" << mimeFormat << ";base64,"
             << imageData.toBase64() << SVG_QUOTE << SVG_ELEMENT_END << Qt::endl;
}

void SvgPaintEngine::updateState(const QPaintEngineState& s)
{
    // Always start fresh
    stateString.clear();

    // stateString = Attribute Settings

    // SVG class attribute, based on mu::engraving::ElementType
    stateStream << SVG_CLASS << getClass(_element) << SVG_QUOTE;

    // Brush and Pen attributes
    stateStream << qbrushToSvg(s.brush());
    stateStream << qpenToSvg(s.pen());

// TBD:  "opacity" attribute: Is it ever used?
//       Or is opacity determined by fill-opacity & stroke-opacity instead?
// PLUS: qFuzzyIsNull() is not officially supported in Qt.
//       Should probably use QFuzzyCompare() instead.
    if (!qFuzzyIsNull(s.opacity() - 1)) {
        stateStream << SVG_OPACITY << s.opacity() << SVG_QUOTE;
    }

    // Translations, SVG transform="translate()", are handled separately from
    // other transformations such as rotation. Qt translates everything, but
    // other transformations do occur, and must be handled here.
    QTransform t = s.painter()->transform();

    // Tablature Note Text:
    // m11 and m22 have floating point flotsam, for example: 1.000000629
    // Both values should be == integer 1, because no scaling is intended.
    // So round them to three decimal places, as MuseScore does elsewhere.
    const qreal m11 = qRound(t.m11() * 1000) / 1000.0;
    const qreal m22 = qRound(t.m22() * 1000) / 1000.0;

    if (m11 == 1 && m22 == 1   // No scaling
        && t.m12() == t.m21()) { // No rotation, etc.
        // No transformation except translation
        _dx = t.m31();
        _dy = t.m32();
    } else {
        // Other transformations are more straightforward with a full matrix
        _dx = 0;
        _dy = 0;
        stateStream << SVG_MATRIX << t.m11() << SVG_COMMA
                    << t.m12() << SVG_COMMA
                    << t.m21() << SVG_COMMA
                    << t.m22() << SVG_COMMA
                    << t.m31() << SVG_COMMA
                    << t.m32() << SVG_RPAREN_QUOTE;
    }
}

void SvgPaintEngine::drawPath(const QPainterPath& p)
{
    QPainterPath clipPath = painter()->clipPath();
    if (!clipPath.isEmpty()) {
        defineClipPath(clipPath);
    }

    stream() << SVG_PATH << stateString;

    // fill-rule is here because UpdateState() doesn't have a QPainterPath arg
    // Majority of <path>s use the default value: fill-rule="nonzero"
    if (p.fillRule() == Qt::OddEvenFill) {
        stream() << SVG_FILL_RULE;
    }

    drawPathData(p);

    if (!clipPath.isEmpty()) {
        setClipPath();
    }

    stream() << SVG_ELEMENT_END << Qt::endl;
}

void SvgPaintEngine::drawPathData(const QPainterPath& p)
{
    // Path data
    stream() << SVG_D;
    for (int i = 0; i < p.elementCount(); ++i) {
        const QPainterPath::Element& e = p.elementAt(i);
        qreal x = e.x + _dx;
        qreal y = e.y + _dy;
        switch (e.type) {
        case QPainterPath::MoveToElement:
            stream() << SVG_MOVE << x << SVG_COMMA << y;
            break;
        case QPainterPath::LineToElement:
            stream() << SVG_LINE << x << SVG_COMMA << y;
            break;
        case QPainterPath::CurveToElement:
            stream() << SVG_CURVE << x << SVG_COMMA << y;
            ++i;
            while (i < p.elementCount()) {
                const QPainterPath::Element& ee = p.elementAt(i);
                if (ee.type == QPainterPath::CurveToDataElement) {
                    stream() << SVG_SPACE << ee.x + _dx
                             << SVG_COMMA << ee.y + _dy;
                    ++i;
                } else {
                    --i;
                    break;
                }
            }
            break;
        default:
            break;
        }
        if (i <= p.elementCount() - 1) {
            stream() << SVG_SPACE;
        }
    }
    stream() << SVG_QUOTE;
}

void SvgPaintEngine::defineClipPath(const QPainterPath& clipPath)
{
    _curClipPathId++;

    if (_replaceClipPathWithMask) {
        stream() << SVG_DEFS_BEGIN << SVG_SPACE << SVG_MASK_BEGIN << SVG_ID << _curClipPathId << SVG_QUOTE << SVG_GT << SVG_SPACE;
    } else {
        stream() << SVG_DEFS_BEGIN << SVG_SPACE << SVG_CLIP_PATH_BEGIN << SVG_ID << _curClipPathId << SVG_QUOTE << SVG_GT << SVG_SPACE;
    }

    stream() << SVG_PATH;
    drawPathData(clipPath);

    if (_replaceClipPathWithMask) {
        stream() << SVG_FILL_RULE << SVG_FILL << "white\"" << SVG_ELEMENT_END << SVG_MASK_END << SVG_DEFS_END << Qt::endl;
    } else {
        stream() << SVG_CLIP_RULE << SVG_ELEMENT_END << SVG_CLIP_PATH_END << SVG_DEFS_END << Qt::endl;
    }
}

void SvgPaintEngine::setClipPath()
{
    if (_replaceClipPathWithMask) {
        stream() << " mask=\"url(#" << _curClipPathId << ")\"";
    } else {
        stream() << " clip-path=\"url(#" << _curClipPathId << ")\"";
    }
}

void SvgPaintEngine::drawPolygon(const QPointF* points, int pointCount,
                                 PolygonDrawMode mode)
{
    Q_ASSERT(pointCount >= 2);

    QPainterPath path(points[0]);
    for (int i=1; i < pointCount; ++i) {
        path.lineTo(points[i]);
    }

    if (mode == PolylineMode) {
        QPainterPath clipPath = painter()->clipPath();
        if (!clipPath.isEmpty()) {
            defineClipPath(clipPath);
        }

        // fixes draw polyline
        painter()->setBrush(Qt::NoBrush);
        updateState(*this->state);

        stream() << SVG_POLYLINE << stateString
                 << SVG_POINTS;
        for (int i = 0; i < pointCount; ++i) {
            const QPointF& pt = points[i];
            stream() << pt.x() + _dx << SVG_COMMA << pt.y() + _dy;
            if (i != pointCount - 1) {
                stream() << SVG_SPACE;
            }
        }
        stream() << SVG_QUOTE << SVG_SPACE;

        if (!clipPath.isEmpty()) {
            setClipPath();
        }

        stream() << SVG_ELEMENT_END << Qt::endl;
    } else {
        path.closeSubpath();
        drawPath(path);
    }
}
