import unittest

from compare_label_golden import compare_payloads


class CompareLabelGoldenTests(unittest.TestCase):
    def test_uses_epsilon_for_coordinates_but_exact_discrete_values(self):
        expected = {"source_svg": "mac.svg", "bbox": {"x": 10.0}, "tick": 480, "type": "Note"}
        actual = {"source_svg": "linux.svg", "bbox": {"x": 10.005}, "tick": 480, "type": "Note"}
        self.assertEqual(compare_payloads(expected, actual, 0.01), [])

        actual["tick"] = 481
        differences = compare_payloads(expected, actual, 0.01)
        self.assertTrue(any("tick" in difference for difference in differences))

    def test_reports_coordinate_drift_beyond_epsilon(self):
        differences = compare_payloads({"x": 10.0}, {"x": 10.02}, 0.01)
        self.assertEqual(len(differences), 1)


if __name__ == "__main__":
    unittest.main()
