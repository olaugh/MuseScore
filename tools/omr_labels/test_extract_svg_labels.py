# SPDX-License-Identifier: GPL-3.0-only
# MuseScore-Studio-CLA-applies

from pathlib import Path
import tempfile
import unittest

from extract_svg_labels import extract_labels


LABELED_SVG = """\
<svg xmlns="http://www.w3.org/2000/svg" width="10mm" height="20mm" viewBox="0 0 100 200">
  <metadata id="musescore-omr-labels" data-schema="org.musescore.omr.svg-labels" data-version="0.1" data-page-index="0"/>
  <g id="mscore-p0-r0" class="mscore-omr-element Note" data-omr-type="Note"
     data-omr-page="0" data-omr-render-index="0" data-omr-subtype="2" data-omr-tick="480"
     data-omr-bbox="10.5 20 3 4" data-omr-source-id="abc" data-omr-staff="1"
     data-omr-track="4" data-omr-voice="0" data-omr-staff-line-width="0.12"
     data-omr-staff-lines="10,20,90,20;10,22,90,22">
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

        self.assertEqual(result["schema_version"], "0.1")
        self.assertEqual(result["coordinate_space"]["view_box"], [0, 0, 100, 200])
        self.assertEqual(len(result["elements"]), 1)
        label = result["elements"][0]
        self.assertEqual(label["render_id"], "mscore-p0-r0")
        self.assertEqual(label["source_id"], "abc")
        self.assertEqual(label["bbox"], {"x": 10.5, "y": 20, "width": 3, "height": 4})
        self.assertEqual(label["staff_lines"][1], {"x1": 10, "y1": 22, "x2": 90, "y2": 22})
        self.assertEqual(label["primitives"][0]["attributes"]["d"], "M10,20L11,21")

    def test_rejects_uninstrumented_svg(self):
        with tempfile.TemporaryDirectory() as directory:
            svg_path = Path(directory, "page.svg")
            svg_path.write_text('<svg xmlns="http://www.w3.org/2000/svg"/>', encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "--omr-labels"):
                extract_labels(svg_path)


if __name__ == "__main__":
    unittest.main()
