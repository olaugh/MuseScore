#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# MuseScore-Studio-CLA-applies
"""Extract MuseScore OMR annotations from an instrumented SVG into JSON."""

from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


SVG_NS = "http://www.w3.org/2000/svg"
LABEL_CLASS = "mscore-omr-element"


def _local_name(tag: str) -> str:
    return tag.rsplit("}", 1)[-1]


def _number(value: str) -> int | float:
    number = float(value)
    if not math.isfinite(number):
        raise ValueError(f"non-finite numeric label value: {value!r}")
    return int(number) if number.is_integer() else number


def _optional_number(attributes: dict[str, str], key: str) -> int | float | None:
    value = attributes.get(key)
    return None if value is None else _number(value)


def _staff_lines(attributes: dict[str, str]) -> list[dict[str, int | float]] | None:
    value = attributes.get("data-omr-staff-lines")
    if value is None:
        return None
    result = []
    for encoded_line in value.split(";"):
        coordinates = encoded_line.split(",")
        if len(coordinates) != 4:
            raise ValueError(f"invalid staff-line geometry: {encoded_line!r}")
        result.append(dict(zip(("x1", "y1", "x2", "y2"), map(_number, coordinates))))
    return result


def _rect(attributes: dict[str, str], key: str) -> dict[str, int | float] | None:
    value = attributes.get(key)
    if value is None:
        return None
    values = value.split()
    if len(values) != 4:
        raise ValueError(f"invalid rectangle in {key}: {value!r}")
    return dict(zip(("x", "y", "width", "height"), map(_number, values)))


def _collision_shape(attributes: dict[str, str]) -> list[dict] | None:
    value = attributes.get("data-omr-collision-shape")
    if value is None:
        return None
    if not value:
        return []
    result = []
    for encoded_rect in value.split(";"):
        values = encoded_rect.split(",")
        if len(values) != 5:
            raise ValueError(f"invalid collision rectangle: {encoded_rect!r}")
        result.append(
            {
                **dict(zip(("x", "y", "width", "height"), map(_number, values[:4]))),
                "ignore_for_layout": values[4] == "1",
            }
        )
    return result


def _system_staves(attributes: dict[str, str]) -> list[dict]:
    value = attributes.get("data-omr-staves", "")
    if not value:
        return []
    result = []
    for encoded_staff in value.split(";"):
        values = encoded_staff.split(",")
        if len(values) != 6:
            raise ValueError(f"invalid system staff: {encoded_staff!r}")
        result.append(
            {
                "staff_index": _number(values[0]),
                "visible": values[1] == "1",
                **dict(zip(("x", "y", "width", "height"), map(_number, values[2:]))),
            }
        )
    return result


def extract_labels(svg_path: Path) -> dict:
    root = ET.parse(svg_path).getroot()
    if _local_name(root.tag) != "svg":
        raise ValueError("input root is not an SVG element")

    metadata = root.find(f"{{{SVG_NS}}}metadata[@id='musescore-omr-labels']")
    if metadata is None:
        raise ValueError("SVG has no MuseScore OMR metadata; export with --omr-labels")

    labels = []
    seen_ids: set[str] = set()
    for group in root.iter(f"{{{SVG_NS}}}g"):
        classes = group.attrib.get("class", "").split()
        if LABEL_CLASS not in classes:
            continue

        render_id = group.attrib.get("id")
        if not render_id:
            raise ValueError("OMR element group has no id")
        if render_id in seen_ids:
            raise ValueError(f"duplicate OMR render id: {render_id}")
        seen_ids.add(render_id)

        bbox_values = group.attrib.get("data-omr-bbox", "").split()
        if len(bbox_values) != 4:
            raise ValueError(f"invalid bbox for {render_id}")

        primitives = []
        for child in group:
            tag = _local_name(child.tag)
            if tag in {"path", "polyline", "polygon", "rect", "line", "image", "text"}:
                primitives.append({"kind": tag, "attributes": dict(child.attrib)})

        labels.append(
            {
                "render_id": render_id,
                "object_id": group.attrib.get("data-omr-object-id"),
                "source_id": group.attrib.get("data-omr-source-id"),
                "type": group.attrib["data-omr-type"],
                "subtype": _optional_number(group.attrib, "data-omr-subtype"),
                "page_index": _number(group.attrib["data-omr-page"]),
                "render_index": _number(group.attrib["data-omr-render-index"]),
                "tick": _optional_number(group.attrib, "data-omr-tick"),
                "staff": _optional_number(group.attrib, "data-omr-staff"),
                "logical_staff": _optional_number(group.attrib, "data-omr-logical-staff"),
                "painted_staff": _optional_number(group.attrib, "data-omr-painted-staff"),
                "staff_move": _optional_number(group.attrib, "data-omr-staff-move"),
                "track": _optional_number(group.attrib, "data-omr-track"),
                "voice": _optional_number(group.attrib, "data-omr-voice"),
                "bbox": dict(zip(("x", "y", "width", "height"), map(_number, bbox_values))),
                "layout_bbox": dict(zip(("x", "y", "width", "height"), map(_number, bbox_values))),
                "collision_bbox": _rect(group.attrib, "data-omr-collision-bbox"),
                "collision_shape": _collision_shape(group.attrib),
                "system": _optional_number(group.attrib, "data-omr-system"),
                "measure": _optional_number(group.attrib, "data-omr-measure"),
                "note_staff_position": _optional_number(group.attrib, "data-omr-note-staff-position"),
                "owner_source_id": group.attrib.get("data-omr-owner-source-id"),
                "owner_object_id": group.attrib.get("data-omr-owner-object-id"),
                "staff_lines": _staff_lines(group.attrib),
                "staff_line_width": _optional_number(group.attrib, "data-omr-staff-line-width"),
                "barline": (
                    {
                        "type": _optional_number(group.attrib, "data-omr-barline-type"),
                        "span_staff": group.attrib.get("data-omr-barline-span-staff") == "1",
                        "span_from": _optional_number(group.attrib, "data-omr-barline-span-from"),
                        "span_to": _optional_number(group.attrib, "data-omr-barline-span-to"),
                    }
                    if "data-omr-barline-type" in group.attrib
                    else None
                ),
                "primitives": primitives,
            }
        )

    labels.sort(key=lambda label: label["render_index"])

    systems = []
    for group in root.iter(f"{{{SVG_NS}}}g"):
        if "mscore-omr-system" not in group.attrib.get("class", "").split():
            continue
        systems.append(
            {
                "system_id": group.attrib["id"],
                "page_index": _number(group.attrib["data-omr-page"]),
                "page_system_index": _number(group.attrib["data-omr-page-system-index"]),
                "score_system_index": _number(group.attrib["data-omr-score-system-index"]),
                "layout_bbox": _rect(group.attrib, "data-omr-bbox"),
                "full_bbox": _rect(group.attrib, "data-omr-full-bbox"),
                "staff_core_bbox": _rect(group.attrib, "data-omr-staff-core-bbox"),
                "staff_line_left_x": _optional_number(group.attrib, "data-omr-staff-line-left-x"),
                "staff_line_right_x": _optional_number(group.attrib, "data-omr-staff-line-right-x"),
                "bracket_left_x": _optional_number(group.attrib, "data-omr-bracket-left-x"),
                "brace_x": _optional_number(group.attrib, "data-omr-brace-x"),
                "initial_barline_x": _optional_number(group.attrib, "data-omr-initial-barline-x"),
                "terminal_barline_x": _optional_number(group.attrib, "data-omr-terminal-barline-x"),
                "start_tick": _optional_number(group.attrib, "data-omr-start-tick"),
                "end_tick": _optional_number(group.attrib, "data-omr-end-tick"),
                "first_measure": _optional_number(group.attrib, "data-omr-first-measure"),
                "last_measure": _optional_number(group.attrib, "data-omr-last-measure"),
                "staves": _system_staves(group.attrib),
            }
        )
    systems.sort(key=lambda system: system["page_system_index"])

    measures = []
    for group in root.iter(f"{{{SVG_NS}}}g"):
        if "mscore-omr-measure" not in group.attrib.get("class", "").split():
            continue
        measures.append(
            {
                "measure_id": group.attrib["id"],
                "page_index": _number(group.attrib["data-omr-page"]),
                "page_system_index": _number(group.attrib["data-omr-system"]),
                "score_measure_index": _number(group.attrib["data-omr-measure"]),
                "start_tick": _number(group.attrib["data-omr-start-tick"]),
                "end_tick": _number(group.attrib["data-omr-end-tick"]),
                "end_barline_type": _number(group.attrib["data-omr-end-barline-type"]),
                "staff_core_bbox": _rect(group.attrib, "data-omr-staff-core-bbox"),
                "staves": _system_staves(group.attrib),
            }
        )
    measures.sort(key=lambda measure: measure["score_measure_index"])
    return {
        "schema": metadata.attrib.get("data-schema"),
        "schema_version": metadata.attrib.get("data-version"),
        "source_svg": svg_path.name,
        "coordinate_space": {
            "name": "svg_viewbox",
            "view_box": [_number(value) for value in root.attrib.get("viewBox", "").split()],
            "width": root.attrib.get("width"),
            "height": root.attrib.get("height"),
            "source_page_bbox": _rect(metadata.attrib, "data-source-page-bbox"),
            "exported_page_bbox": _rect(metadata.attrib, "data-exported-page-bbox"),
            "units": metadata.attrib.get("data-units"),
            "units_per_mm": _optional_number(metadata.attrib, "data-units-per-mm"),
            "spatium": _optional_number(metadata.attrib, "data-spatium"),
        },
        "systems": systems,
        "measures": measures,
        "elements": labels,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("svg", type=Path)
    parser.add_argument("output", nargs="?", type=Path, help="defaults to <svg>.labels.json")
    args = parser.parse_args()

    output = args.output or args.svg.with_suffix(".labels.json")
    payload = extract_labels(args.svg)
    output.write_text(json.dumps(payload, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
