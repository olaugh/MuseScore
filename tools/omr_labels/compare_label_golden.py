#!/usr/bin/env python3
"""Compare an OMR label sidecar with a golden using staff-space tolerance."""

from __future__ import annotations

import argparse
import json
from pathlib import Path


IGNORED_KEYS = {"source_svg"}


def compare_payloads(expected: object, actual: object, tolerance: float, path: str = "$") -> list[str]:
    differences: list[str] = []
    if isinstance(expected, dict) and isinstance(actual, dict):
        expected_keys = set(expected) - IGNORED_KEYS
        actual_keys = set(actual) - IGNORED_KEYS
        if expected_keys != actual_keys:
            differences.append(f"{path}: keys differ: expected={sorted(expected_keys)}, actual={sorted(actual_keys)}")
            return differences
        for key in sorted(expected_keys):
            differences.extend(compare_payloads(expected[key], actual[key], tolerance, f"{path}.{key}"))
        return differences
    if isinstance(expected, list) and isinstance(actual, list):
        if len(expected) != len(actual):
            return [f"{path}: list length differs: expected={len(expected)}, actual={len(actual)}"]
        for index, (expected_item, actual_item) in enumerate(zip(expected, actual)):
            differences.extend(compare_payloads(expected_item, actual_item, tolerance, f"{path}[{index}]"))
        return differences
    if isinstance(expected, bool) or isinstance(actual, bool):
        if expected != actual:
            differences.append(f"{path}: expected={expected!r}, actual={actual!r}")
        return differences
    if isinstance(expected, int) and isinstance(actual, int):
        if expected != actual:
            differences.append(f"{path}: expected={expected}, actual={actual}")
        return differences
    if isinstance(expected, (int, float)) and isinstance(actual, (int, float)):
        if abs(float(expected) - float(actual)) > tolerance:
            differences.append(
                f"{path}: expected={expected}, actual={actual}, delta={abs(float(expected) - float(actual)):.6f}, tolerance={tolerance:.6f}"
            )
        return differences
    if expected != actual:
        differences.append(f"{path}: expected={expected!r}, actual={actual!r}")
    return differences


def compare_files(expected_path: Path, actual_path: Path, epsilon_spatium: float) -> tuple[float, list[str]]:
    expected = json.loads(expected_path.read_text(encoding="utf-8"))
    actual = json.loads(actual_path.read_text(encoding="utf-8"))
    spatium = float(expected["coordinate_space"]["spatium"])
    tolerance = spatium * epsilon_spatium
    return tolerance, compare_payloads(expected, actual, tolerance)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("expected", type=Path)
    parser.add_argument("actual", type=Path)
    parser.add_argument("--epsilon-spatium", type=float, default=0.01)
    args = parser.parse_args()
    tolerance, differences = compare_files(args.expected, args.actual, args.epsilon_spatium)
    if differences:
        print(f"golden mismatch ({len(differences)} differences, coordinate tolerance {tolerance:.6f})")
        for difference in differences[:100]:
            print(difference)
        return 1
    print(f"golden match (coordinate tolerance {tolerance:.6f})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
