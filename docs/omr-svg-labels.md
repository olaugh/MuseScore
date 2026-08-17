# OMR labels in SVG export

This fork can attach machine-readable engraving labels to MuseScore Studio SVG
output. The feature is opt-in and does not alter the appearance of the score.

```sh
mscore --omr-labels -o page.svg score.mscz
python3 tools/omr_labels/extract_svg_labels.py page.svg
```

The SVG contains one `g.mscore-omr-element` group for each painted
`EngravingItem`. A group records its page-local final-render bounding box,
element type and subtype, musical tick, render index, staff/track/voice when
applicable, and persistent MuseScore EID when the source object owns one. The
group's child paths and other SVG primitives are the geometry actually painted
by MuseScore. Staff groups additionally carry each individual final-coordinate
line segment and line width; barlines carry their semantic type and staff span.

`extract_svg_labels.py` validates these annotations and creates
`page.labels.json`. Coordinates use the SVG `viewBox`; rasterization therefore
requires only the ordinary viewBox-to-pixel scale. Trimmed exports have their
label bounding boxes translated into the trimmed SVG coordinate system.

## Current scope

Version 0.1 establishes final-render identity, ownership, bounds, and raw SVG
geometry. Planned schema additions include explicit individual staff-line
segments, semantic barline types, system and measure ownership, spanner
relations, and normalized path geometry.
