# SPDX-License-Identifier: GPL-3.0-only
# MuseScore-Studio-CLA-applies

from pathlib import Path
import tempfile
import unittest

from extract_svg_labels import extract_labels


LABELED_SVG = """\
<svg xmlns="http://www.w3.org/2000/svg" width="10mm" height="20mm" viewBox="0 0 100 200">
  <metadata id="musescore-omr-labels" data-schema="org.musescore.omr.svg-labels" data-version="0.2" data-page-index="0"
    data-source-page-bbox="0 0 100 200" data-exported-page-bbox="5 10 90 180"/>
  <g id="mscore-p0-system-0" class="mscore-omr-system" data-omr-page="0"
    data-omr-page-system-index="0" data-omr-score-system-index="2" data-omr-bbox="10 20 80 40"
    data-omr-full-bbox="8 15 84 50" data-omr-start-tick="0" data-omr-end-tick="1920"
    data-omr-first-measure="4" data-omr-last-measure="7" data-omr-staves="0,1,10,20,80,10;1,1,10,40,80,10"/>
  <g id="mscore-p0-system-1" class="mscore-omr-system" data-omr-page="0"
    data-omr-page-system-index="1" data-omr-score-system-index="3" data-omr-bbox="0 0 100 10"
    data-omr-full-bbox="0 0 100 10" data-omr-staves=""/>
  <g id="mscore-p0-r0" class="mscore-omr-element Note" data-omr-type="Note"
     data-omr-page="0" data-omr-render-index="0" data-omr-subtype="2" data-omr-tick="480"
     data-omr-bbox="10.5 20 3 4" data-omr-source-id="abc" data-omr-staff="1"
     data-omr-track="4" data-omr-voice="0" data-omr-staff-line-width="0.12"
     data-omr-staff-lines="10,20,90,20;10,22,90,22" data-omr-system="0" data-omr-measure="4"
     data-omr-collision-bbox="10 20 3 4" data-omr-collision-shape="10,20,1,4,0;12,20,1,4,1">
    <path class="Note" d="M10,20L11,21" fill="#000000"/>
  </g>
</svg>
"""


class ExtractSvgLabelsTests(unittest.TestCase):
    def test_extracts_identity_geometry_and_coordinates(self):
        with tempfile.TemporaryDirectory() as directory:
            svg_path = Path(directory, "page.svg")
            svg_path.write_text(LABELED_SVG, encoding="utf-8")
            result = extract_labels(svg_path)

        self.assertEqual(result["schema_version"], "0.2")
        self.assertEqual(result["coordinate_space"]["view_box"], [0, 0, 100, 200])
        self.assertEqual(result["coordinate_space"]["exported_page_bbox"]["y"], 10)
        self.assertEqual(result["systems"][0]["score_system_index"], 2)
        self.assertEqual(len(result["systems"][0]["staves"]), 2)
        self.assertIsNone(result["systems"][1]["first_measure"])
        self.assertEqual(result["systems"][1]["staves"], [])
        self.assertEqual(len(result["elements"]), 1)
        label = result["elements"][0]
        self.assertEqual(label["render_id"], "mscore-p0-r0")
        self.assertEqual(label["source_id"], "abc")
        self.assertEqual(label["bbox"], {"x": 10.5, "y": 20, "width": 3, "height": 4})
        self.assertEqual(label["staff_lines"][1], {"x1": 10, "y1": 22, "x2": 90, "y2": 22})
        self.assertEqual(label["collision_shape"][1]["ignore_for_layout"], True)
        self.assertEqual(label["system"], 0)
        self.assertEqual(label["primitives"][0]["attributes"]["d"], "M10,20L11,21")

    def test_rejects_uninstrumented_svg(self):
        with tempfile.TemporaryDirectory() as directory:
            svg_path = Path(directory, "page.svg")
            svg_path.write_text('<svg xmlns="http://www.w3.org/2000/svg"/>', encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "--omr-labels"):
                extract_labels(svg_path)


if __name__ == "__main__":
    unittest.main()
