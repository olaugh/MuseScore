# OMR labels in SVG export

This fork can attach machine-readable engraving labels to MuseScore Studio SVG
output. The feature is opt-in and does not alter the appearance of the score.

```sh
mscore --omr-labels -o page.svg score.mscz
python3 tools/omr_labels/extract_svg_labels.py page.svg
```

The initial MuseScore dataset path uses native `.mscz` or `.mscx` as its source
of truth. MEI import is not part of this renderer's production path; Verovio
owns MEI-native rendering. MusicXML is currently limited to small
cross-renderer conformance fixtures. A future bulk importer must round-trip and
structurally audit every file before freezing it as native MuseScore data.

The SVG contains one `g.mscore-omr-element` group for each painted
`EngravingItem`. A group records its page-local final-render bounding box,
element type and subtype, musical tick, render index, staff/track/voice when
applicable, and persistent MuseScore EID when the source object owns one. The
per-export `object_id` groups painted fragments and provides relationship
targets even for legacy native files that contain no persistent EIDs. It is not
a replacement for EID and is not expected to survive reflow. Each group's child
paths and other SVG primitives are the geometry actually painted
by MuseScore. `layout_bbox` is the element's ordinary layout box;
`collision_bbox` and `collision_shape` expose MuseScore's rectangle-based
collision skyline, including each rectangle's `ignore_for_layout` flag. The
collision shape is useful for spacing and collision audits but is not an ink
mask; the SVG primitives remain the painted-shape authority.
Staff groups additionally carry each individual final-coordinate
line segment and line width; barlines carry their semantic type and staff span.

Pages record both their original page rectangle and exported rectangle, making
trim offsets explicit, plus SVG units per millimeter and score spatium. Systems
are first-class records with page-local and score-global indices, full extents,
tick and measure ranges, and the bounds and visibility of every staff. The
primary `staff_core_bbox` spans vertically from the top line of the first
visible staff to the bottom line of the last and horizontally from the brace,
initial barline, or first staff line to the terminal barline. Brace, bracket,
initial-barline, terminal-barline, and raw staff-line endpoints remain explicit
so downstream policy can change without regenerating labels. Frame-only
systems are retained with no tick/measure range and no staves.

Measures are also first-class records. Each carries its score-global index,
system ownership, tick range, end-barline type, aggregate staff-core region,
and one staff-line region per staff. Elements link back to their system and
measure when that ownership exists in MuseScore's engraving tree.

`extract_svg_labels.py` validates these annotations and creates
`page.labels.json`. Coordinates use the SVG `viewBox`; rasterization therefore
requires only the ordinary viewBox-to-pixel scale. Trimmed exports have their
label bounding boxes translated into the trimmed SVG coordinate system.

## Schema 1.0 scope

Version 1.0 freezes final-render identity, ownership, layout and collision
bounds, raw SVG geometry, physical coordinate metadata, systems, measures,
staff lines, semantic system endpoints, typed barlines, renderer-native
notehead staff positions, logical-versus-painted staff ownership, and
ledger-line-to-chord object relations. OMR metadata is serialized to three
decimal places; painted SVG remains untouched. The remaining engine-only
addition is logical spanner anchors and ordered system fragments. Masks,
contours, and path bounds stay sidecar-derived from the isolated SVG groups.

## Golden sidecar determinism

Golden tests compare discrete identity, type, count, and relationship fields
exactly while allowing coordinate drift of 0.01 spatium by default. SVG bytes
are deliberately not golden-tested because text shaping and path serialization
can vary without changing label semantics.

```sh
python3 tools/omr_labels/compare_label_golden.py \
  expected.labels.json actual.labels.json
```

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
