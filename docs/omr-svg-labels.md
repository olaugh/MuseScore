# OMR labels in SVG export

This fork can attach machine-readable engraving labels to MuseScore Studio SVG
output. The feature is opt-in and does not alter the appearance of the score.

```sh
mscore --omr-labels -o page.svg score.mscz
python3 tools/omr_labels/extract_svg_labels.py page.svg
```

For dataset generation, use native MuseScore `.mscz` or `.mscx` as the source
of truth. MEI import is not part of this renderer's production path; Verovio
owns MEI-native rendering. MusicXML is used only for small cross-renderer
conformance fixtures where both importers can be audited explicitly.

The SVG contains one `g.mscore-omr-element` group for each painted
`EngravingItem`. A group records its page-local final-render bounding box,
element type and subtype, musical tick, render index, staff/track/voice when
applicable, and persistent MuseScore EID when the source object owns one. The
group's child paths and other SVG primitives are the geometry actually painted
by MuseScore. `layout_bbox` is the element's ordinary layout box;
`collision_bbox` and `collision_shape` expose MuseScore's rectangle-based
collision skyline, including each rectangle's `ignore_for_layout` flag. The
collision shape is useful for spacing and collision audits but is not an ink
mask; the SVG primitives remain the painted-shape authority.
Staff groups additionally carry each individual final-coordinate
line segment and line width; barlines carry their semantic type and staff span.

Pages record both their original page rectangle and exported rectangle, making
trim offsets explicit. Systems are first-class records with page-local and
score-global indices, full extents, tick and measure ranges, and the bounds and
visibility of every staff. Elements link back to their system and measure when
that ownership exists in MuseScore's engraving tree. Frame-only systems are
retained with no tick/measure range and no staves instead of being dropped or
misclassified as musical systems.

`extract_svg_labels.py` validates these annotations and creates
`page.labels.json`. Coordinates use the SVG `viewBox`; rasterization therefore
requires only the ordinary viewBox-to-pixel scale. Trimmed exports have their
label bounding boxes translated into the trimmed SVG coordinate system.

## Current scope

Version 0.2 establishes final-render identity, ownership, layout and collision
bounds, raw SVG geometry, systems, staff lines, and barlines. Planned schema
additions include spanner relations, source-format IDs, and normalized ink-path
geometry.

## Cross-renderer structural smoke test

Render the same MusicXML through this fork and Verovio, extract every MuseScore
page, then compare normalized structure:

```sh
python3 tools/omr_labels/compare_renderer_structure.py \
  --musescore page-1.labels.json page-2.labels.json \
  --verovio verovio.svg
```

The comparison normalizes MuseScore's per-staff painted barlines into unique
measure-ending ticks and reports renderer reflow (pages, systems, and visible
staves) separately. Page/system counts are not parity failures because the two
engravers legitimately choose different line and page breaks.
