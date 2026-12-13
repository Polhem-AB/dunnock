"""The engine against its language-neutral cases (cases.json), through dunnock.nest."""

from __future__ import annotations

import json
from datetime import date
from pathlib import Path

import pytest

import dunnock
from checker import box, place, placed_in_holes, solid

CASES = json.loads(Path(__file__).with_name("cases.json").read_text(encoding="utf-8"))["cases"]
TOL = 1e-6


def parts_of(case: dict) -> list[dunnock.Part]:
    return [dunnock.Part(p["id"], p["outline"], p["quantity"], p.get("holes", ()),
                         date.fromisoformat(p["planned_start"]) if "planned_start" in p else None)
            for p in case["parts"]]


def run(case: dict) -> dunnock.Result:
    sheets = [dunnock.Sheet(s["length_mm"], s["width_mm"], s.get("stock", 0), s["id"]) for s in case["sheets"]]
    return dunnock.nest(parts_of(case), sheets, **case["settings"])


def allowed_rotation(rotations: list[int], rotation) -> bool:
    """With quarter turns a part drawn at an angle is straightened first, so any angle at 1e-6° is allowed there."""
    if 90 in rotations:
        return 0 <= rotation < 360 and abs(rotation * 1e6 - round(rotation * 1e6)) < 1e-3
    return isinstance(rotation, int) and rotation in rotations


def close(actual, expected) -> bool:
    if expected is None or actual is None:
        return actual is expected
    return abs(actual - expected) <= TOL


def check_always(case: dict, plan: dunnock.Plan) -> None:
    edge = case["settings"]["edge_mm"]
    for layout in plan.sheets:
        for p in layout.placements:
            assert allowed_rotation(case["settings"]["rotations"], p.rotation_deg), f"{p} turned against the setting"
            x0, y0, x1, y1 = box(place(p)[0])
            assert x0 >= edge and y0 >= edge, f"{p} closer than {edge} to the lower or left edge"
            assert x1 <= layout.sheet.length_mm - edge and y1 <= layout.sheet.width_mm - edge, (
                f"{p} closer than {edge} to the far edge")


def check_expect(case: dict, plan: dunnock.Plan, expect: dict) -> None:
    sheets = plan.sheets
    spacing = case["settings"]["spacing_mm"]
    for key, want in expect.items():
        if key == "sheet_count":
            assert len(sheets) == want
        elif key == "placements_per_sheet":
            assert [len(layout.placements) for layout in sheets] == want
        elif key == "placed_total":
            assert sum(len(layout.placements) for layout in sheets) == want
        elif key == "unplaced":
            assert list(plan.unplaced.items()) == list(want.items())
        elif key == "stock_status":
            assert plan.stock_status == want
        elif key == "sheets_of_part":
            got: dict[str, list[int]] = {}
            for number, layout in enumerate(sheets, start=1):
                for p in layout.placements:
                    if got.setdefault(p.part_id, [])[-1:] != [number]:
                        got[p.part_id].append(number)
            assert got == want
        elif key in ("utilisation", "sheet_kg", "waste_kg"):
            assert close(getattr(plan, key), want), f"{key} {getattr(plan, key)} != {want}"
        elif key == "sheet_utilisation":
            assert len(sheets) == len(want)
            assert all(close(layout.utilisation, w) for layout, w in zip(sheets, want, strict=True))
        elif key == "remnant":
            if want is None:
                assert plan.remnant is None
            else:
                got = plan.remnant
                assert got is not None and all(close(getattr(got, k), want[k]) for k in ("length_mm", "width_mm", "kg"))
        elif key == "first_rotation_in":
            assert sheets[0].placements[0].rotation_deg in want
        elif key == "sheet_ids":
            assert [layout.sheet.id for layout in sheets] == want
        elif key == "sheets_per_id":
            counts: dict[str, int] = {}
            for layout in sheets:
                counts[layout.sheet.id] = counts.get(layout.sheet.id, 0) + 1
            assert counts == want
        elif key == "rotations_per_sheet":
            assert [[p.rotation_deg for p in layout.placements] for layout in sheets] == want
        elif key == "rotations_mod_90":
            got = sorted({round(p.rotation_deg % 90, 6) for layout in sheets for p in layout.placements})
            assert len(got) == len(want) and all(close(a, b) for a, b in zip(got, sorted(want), strict=True)), got
        elif key == "first_part_per_sheet":
            assert [layout.placements[0].part_id for layout in sheets] == want
        elif key == "x_mm_per_sheet":
            got = [sorted(p.x_mm for p in layout.placements) for layout in sheets]
            assert len(got) == len(want)
            assert all(len(g) == len(w) and all(close(a, b) for a, b in zip(g, w, strict=True))
                       for g, w in zip(got, want, strict=True))
        elif key == "rectangle_spacing":
            for layout in sheets:
                boxes = [box(place(p)[0]) for p in layout.placements]
                for i, a in enumerate(boxes):
                    for b in boxes[i + 1:]:
                        gap = max(b[0] - a[2], a[0] - b[2], b[1] - a[3], a[1] - b[3])
                        assert gap >= spacing, f"parts {a} and {b} are {gap} mm apart, spacing {spacing}"
        elif key == "shape_spacing":
            manifold3d = pytest.importorskip("manifold3d")
            for layout in sheets:
                shapes = [solid(p).offset(spacing / 2 - 0.001, manifold3d.JoinType.Round, 2.0, 64)
                          for p in layout.placements]
                for i, a in enumerate(shapes):
                    for b in shapes[i + 1:]:
                        assert (a ^ b).area() < 1e-6
        elif key == "placed_in_holes":
            assert placed_in_holes(plan) == want
        else:
            raise AssertionError(f"unknown expect key {key}")


@pytest.mark.parametrize("case", CASES, ids=[c["name"] for c in CASES])
def test_case(case):
    expect = case["expect"]
    if "error" in expect:
        with pytest.raises(dunnock.InvalidInputError, match=expect["error"]):
            run(case)
        return
    result = run(case)
    assert [plan.strategy for plan in result.plans] == expect["strategies"]
    for plan in result.plans:
        check_always(case, plan)
        check_expect(case, plan, expect.get(plan.strategy, {}))
