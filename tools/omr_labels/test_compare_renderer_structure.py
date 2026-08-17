import json
from pathlib import Path
import tempfile
import unittest

from compare_renderer_structure import compare


class CompareRendererStructureTests(unittest.TestCase):
    def test_normalizes_per_staff_musescore_barlines(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            labels = root / "page.json"
            labels.write_text(json.dumps({
                "systems": [{"first_measure": 0, "last_measure": 1, "staves": [
                    {"visible": True}, {"visible": True}
                ]}],
                "elements": [
                    {"tick": 0, "barline": {}}, {"tick": 0, "barline": {}},
                    {"tick": 480, "barline": {}}, {"tick": 480, "barline": {}},
                ],
            }), encoding="utf-8")
            svg = root / "verovio.svg"
            svg.write_text('''<svg xmlns="http://www.w3.org/2000/svg"><g class="system"><g class="measure"><g class="staff"/></g><g class="measure"><g class="staff"/></g><g class="barLine"/></g></svg>''', encoding="utf-8")

            result = compare([labels], svg)

            self.assertEqual(result["musescore"]["painted_barline_elements"], 4)
            self.assertEqual(result["musescore"]["measure_end_barlines"], 1)
            self.assertEqual(result["verovio"]["measure_end_barlines"], 1)
            self.assertTrue(all(result["parity"].values()))


if __name__ == "__main__":
    unittest.main()
