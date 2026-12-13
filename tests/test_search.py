"""The search (docs/engine.md "Search"): after the plain fill the engine spends a counted amount of work on a beam
fill and a squeeze, and keeps the better plan. Also the two switches (`straighten`, `search`), the cleaning of a
part that is not simple at 1 µm, and the turn order that does not depend on how a part is drawn.

Every layout here is checked by checker.check_layouts (manifold3d, not the engine's own geometry)."""

from __future__ import annotations

import hashlib
import math

import pytest

import dunnock
from checker import check_layouts
from dunnock import Part

SHEET = dunnock.Sheet(2500.0, 1250.0)
ELL = ((0.0, 0.0), (400.0, 0.0), (400.0, 100.0), (100.0, 100.0), (100.0, 400.0), (0.0, 400.0))
TRIANGLE = ((0.0, 0.0), (500.0, 0.0), (0.0, 300.0))


def nest(parts, rotations=(0, 90, 180, 270), **switches) -> dunnock.Result:
    return dunnock.nest(parts, SHEET, spacing_mm=5.0, edge_mm=5.0, rotations=rotations, remnant_min_mm=300.0,
                        **switches)


def best(parts, rotations=(0, 90, 180, 270), **switches) -> dunnock.Plan:
    result = nest(parts, rotations, **switches)
    assert check_layouts(result, 5.0, 5.0) > 0
    return result.highest_utilisation


def counts(plan: dunnock.Plan) -> list[int]:
    return [len(layout.placements) for layout in plan.sheets]


def used_end(layout: dunnock.SheetLayout) -> float:
    """The far right end of a sheet's parts."""
    return max(x for p in layout.placements for x, _ in p.outline)


def turned(points, quarter_turns: int):
    for _ in range(quarter_turns):
        points = [(-y, x) for x, y in points]
    low_x, low_y = min(x for x, _ in points), min(y for _, y in points)
    return tuple((x - low_x + 0.0, y - low_y + 0.0) for x, y in points)


@pytest.mark.parametrize("switch", ["straighten", "search"])
@pytest.mark.parametrize("value", [1, 0, "yes", None])
def test_a_switch_that_is_not_a_bool_is_refused(switch, value):
    with pytest.raises(dunnock.InvalidInputError, match=switch):
        nest([Part("L", ELL, 4)], **{switch: value})


def test_the_l_bracket_job_takes_two_sheets_where_the_plain_fill_takes_three():
    plain = best([Part("L", ELL, 60)], search=False)
    searched = best([Part("L", ELL, 60)])
    assert counts(plain) == [29, 29, 2]
    assert len(searched.sheets) == 2 and sum(counts(searched)) == 60 and not searched.unplaced


@pytest.mark.parametrize("parts", [
    (Part("tri", TRIANGLE, 30),),
    (Part("L", ELL, 12), Part("tri", TRIANGLE, 12)),
    (Part("L", ELL, 20), Part("plate", ((0.0, 0.0), (240.0, 0.0), (240.0, 140.0), (0.0, 140.0)), 9)),
], ids=["triangles", "brackets and triangles", "brackets and plates"])
def test_the_search_never_gives_a_worse_plan_than_the_plain_fill(parts):
    searched = nest(parts)
    assert check_layouts(searched, 5.0, 5.0) > 0
    plain = nest(parts, search=False)
    for with_search, without in zip(searched.plans, plain.plans, strict=True):
        assert with_search.strategy == without.strategy
        assert not with_search.unplaced and not without.unplaced
        assert len(with_search.sheets) <= len(without.sheets)
        if len(with_search.sheets) == len(without.sheets):
            # The remnant of the last sheet only grows (it is None when the strip is narrower than the setting).
            remnant = lambda plan: plan.remnant.length_mm if plan.remnant else 0.0  # noqa: E731
            assert remnant(with_search) >= remnant(without)


def test_a_job_that_fits_one_sheet_is_packed_for_a_shorter_used_length():
    plain = best([Part("tri", TRIANGLE, 20)], search=False)
    searched = best([Part("tri", TRIANGLE, 20)])
    assert len(plain.sheets) == len(searched.sheets) == 1
    assert used_end(searched.sheets[0]) < used_end(plain.sheets[0]) - 50.0
    assert searched.remnant.length_mm > plain.remnant.length_mm + 50.0


def test_rectangles_give_the_same_output_with_and_without_the_search():
    parts = (Part("a", ((0.0, 0.0), (300.0, 0.0), (300.0, 150.0), (0.0, 150.0)), 30),
             Part("b", ((0.0, 0.0), (95.0, 0.0), (95.0, 60.0), (0.0, 60.0)), 80))
    assert nest(parts).engine_output == nest(parts, search=False).engine_output


def test_parts_in_holes_stay_in_their_holes_through_the_squeeze():
    frame = Part("frame", ((0.0, 0.0), (600.0, 0.0), (600.0, 400.0), (0.0, 400.0)), 5,
                 [((50.0, 50.0), (550.0, 50.0), (550.0, 350.0), (50.0, 350.0))])
    plate = Part("plate", ((0.0, 0.0), (240.0, 0.0), (240.0, 140.0), (0.0, 140.0)), 20)
    plan = best([frame, plate, Part("L", ELL, 4)])  # the checker measures a plate to its frame's hole edge
    assert len(plan.sheets) == 1 and not plan.unplaced
    placements = plan.sheets[0].placements
    holes = [p.holes[0] for p in placements if p.part_id == "frame"]
    inside = 0
    for p in (p for p in placements if p.part_id == "plate"):
        x0, y0 = min(x for x, _ in p.outline), min(y for _, y in p.outline)
        x1, y1 = max(x for x, _ in p.outline), max(y for _, y in p.outline)
        inside += any(min(x for x, _ in h) < x0 and x1 < max(x for x, _ in h)
                      and min(y for _, y in h) < y0 and y1 < max(y for _, y in h) for h in holes)
    assert inside == 20


def test_without_straightening_a_part_drawn_at_an_angle_takes_quarter_turns_only():
    c, s = math.cos(math.radians(30)), math.sin(math.radians(30))
    bar = [(x * c - y * s, x * s + y * c) for x, y in ((0, 0), (400, 0), (400, 60), (0, 60))]
    low_x, low_y = min(x for x, _ in bar), min(y for _, y in bar)
    part = Part("bar", [(round(x - low_x, 6), round(y - low_y, 6)) for x, y in bar], 40)
    straightened = best([part])
    assert all(abs(p.rotation_deg % 90 - 60.0) < 1e-3 for layout in straightened.sheets for p in layout.placements)
    kept = best([part], straighten=False)
    rotations = {p.rotation_deg for layout in kept.sheets for p in layout.placements}
    assert rotations <= {0, 90, 180, 270} and all(isinstance(r, int) for r in rotations)
    assert not kept.unplaced


#: A plate with a slit 0.4 µm wide: a simple polygon as drawn, but at the engine's 1 µm grid the slit's two sides
#: fall on one line.
SLIT = ((0.0, 0.0), (200.0, 0.0), (200.0, 50.0), (80.0, 50.0002), (200.0, 50.0004), (200.0, 120.0), (0.0, 120.0))


@pytest.mark.parametrize("rotations", [(0, 90, 180, 270), (0, 180), (0,)])
def test_a_part_that_is_simple_as_drawn_but_not_at_one_micrometre_is_cleaned_and_placed(rotations):
    plan = best([Part("slit", SLIT, 12)], rotations)  # the checker places the drawn part
    assert not plan.unplaced and sum(counts(plan)) == 12
    assert all(isinstance(p.rotation_deg, int) for layout in plan.sheets for p in layout.placements)


def test_a_ring_that_crosses_itself_as_drawn_does_not_fit():
    bowtie = Part("bad", ((0.0, 0.0), (100.0, 100.0), (100.0, 0.0), (0.0, 100.0)), 3)
    assert nest([bowtie, Part("L", ELL, 2)]).highest_utilisation.unplaced == {"bad": 3}


@pytest.mark.parametrize("search", [False, True])
def test_the_same_part_drawn_at_each_quarter_turn_gives_the_same_sheets(search):
    found = [counts(best([Part("L", turned(ELL, quarter_turns), 60)], search=search)) for quarter_turns in range(4)]
    if not search:
        assert found == [[29, 29, 2]] * 4, found
    else:
        # The search also starts once from the drawing's own turn order, so the sheets may differ by a part;
        # every drawing gets two sheets.
        assert [len(c) for c in found] == [2] * 4 and all(sum(c) == 60 for c in found), found


def test_a_rectangle_keeps_the_turn_order_of_the_drawing():
    upright = Part("r", ((0.0, 0.0), (100.0, 0.0), (100.0, 300.0), (0.0, 300.0)), 5)
    assert best([upright]).sheets[0].placements[0].rotation_deg == 0


def test_the_output_is_the_same_three_times_in_one_process():
    parts = [Part("L", ELL, 10), Part("tri", TRIANGLE, 10)]
    assert len({hashlib.sha256(nest(parts).engine_output.encode()).hexdigest() for _ in range(3)}) == 1
