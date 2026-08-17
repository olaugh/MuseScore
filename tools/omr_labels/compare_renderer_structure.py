#!/usr/bin/env python3
"""Compare normalized structural labels from MuseScore and Verovio renders."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import xml.etree.ElementTree as ET


SVG_NS = "http://www.w3.org/2000/svg"


def _original_groups(root: ET.Element, class_name: str) -> list[ET.Element]:
    result = []
    for group in root.iter(f"{{{SVG_NS}}}g"):
        classes = group.attrib.get("class", "").split()
        if class_name in classes and "bounding-box" not in classes and "content-bounding-box" not in classes:
            result.append(group)
    return result


def summarize_musescore(paths: list[Path]) -> dict:
    pages = [json.loads(path.read_text(encoding="utf-8")) for path in paths]
    systems = [system for page in pages for system in page["systems"]]
    musical_systems = [system for system in systems if system["first_measure"] is not None]
    measures = {
        measure
        for system in musical_systems
        for measure in range(int(system["first_measure"]), int(system["last_measure"]) + 1)
    }
    elements = [element for page in pages for element in page["elements"]]
    barlines = [element for element in elements if element["barline"] is not None]
    barline_ticks = {element["tick"] for element in barlines}
    # MuseScore paints an explicit opening barline at the score's initial tick;
    # Verovio's measure-level barLine groups represent measure endings.
    measure_end_ticks = barline_ticks - ({min(barline_ticks)} if barline_ticks else set())
    return {
        "pages": len(pages),
        "systems": len(musical_systems),
        "nonmusical_system_frames": len(systems) - len(musical_systems),
        "visible_staves_per_system": [sum(staff["visible"] for staff in system["staves"]) for system in musical_systems],
        "measures": len(measures),
        "measure_end_barlines": len(measure_end_ticks),
        "painted_barline_elements": len(barlines),
    }


def summarize_verovio(path: Path) -> dict:
    root = ET.parse(path).getroot()
    systems = _original_groups(root, "system")
    staves_per_system = []
    for system in systems:
        measures = _original_groups(system, "measure")
        staves_per_system.append(len(_original_groups(measures[0], "staff")) if measures else 0)
    return {
        "pages": 1,
        "systems": len(systems),
        "nonmusical_system_frames": 0,
        "visible_staves_per_system": staves_per_system,
        "measures": len(_original_groups(root, "measure")),
        "measure_end_barlines": len(_original_groups(root, "barLine")),
        "painted_barline_elements": len(_original_groups(root, "barLine")),
    }


def compare(musescore_paths: list[Path], verovio_path: Path) -> dict:
    musescore = summarize_musescore(musescore_paths)
    verovio = summarize_verovio(verovio_path)
    comparable_fields = ("measures", "measure_end_barlines")
    return {
        "musescore": musescore,
        "verovio": verovio,
        "parity": {field: musescore[field] == verovio[field] for field in comparable_fields},
        "notes": [
            "System and page counts may differ because each renderer performs its own reflow.",
            "MuseScore paints one barline element per staff and an opening boundary; measure_end_barlines deduplicates by tick and omits the opening boundary.",
        ],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--musescore", type=Path, nargs="+", required=True, help="MuseScore OMR label JSON files, in page order")
    parser.add_argument("--verovio", type=Path, required=True, help="Verovio SVG for the same score")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    payload = compare(args.musescore, args.verovio)
    encoded = json.dumps(payload, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_text(encoded, encoding="utf-8")
    else:
        print(encoded, end="")
    return 0 if all(payload["parity"].values()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
