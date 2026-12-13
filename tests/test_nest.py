import math
from datetime import date

import pytest

import dunnock
from dunnock import InvalidInputError, Part, Sheet

SHEET = Sheet(1000, 500)
SQUARE = [(0, 0), (100, 0), (100, 100), (0, 100)]
# Within the engine's 4 µm on the spacing, and float rounding of the placed coordinates.
TOLERANCE_MM = 0.005


def box(ring):
    xs, ys = [x for x, _ in ring], [y for _, y in ring]
    return min(xs), min(ys), max(xs), max(ys)


def all_placements(plan):
    return [(layout, p) for layout in plan.sheets for p in layout.placements]


def test_rectangles_are_placed_inside_the_edges_and_apart():
    parts = [Part("a", [(0, 0), (200, 0), (200, 100), (0, 100)], quantity=6), Part("b", SQUARE, quantity=8)]

    plan = dunnock.nest(parts, SHEET, spacing_mm=5, edge_mm=10, search=False).highest_utilisation

    placed = all_placements(plan)
    assert sorted(p.part_id for _, p in placed) == ["a"] * 6 + ["b"] * 8
    assert plan.unplaced == {} and plan.stock_status == "must_order"
    for layout, p in placed:
        x0, y0, x1, y1 = box(p.outline)
        assert (x0, y0) == pytest.approx((p.x_mm, p.y_mm))
        assert x0 >= 10 - TOLERANCE_MM and y0 >= 10 - TOLERANCE_MM
        assert x1 <= layout.sheet.length_mm - 10 + TOLERANCE_MM and y1 <= layout.sheet.width_mm - 10 + TOLERANCE_MM
    for layout in plan.sheets:
        boxes = [box(p.outline) for p in layout.placements]
        for i, a in enumerate(boxes):
            for b in boxes[i + 1:]:
                gap = max(b[0] - a[2], a[0] - b[2], b[1] - a[3], a[1] - b[3])
                assert gap >= 5 - TOLERANCE_MM


def test_a_small_part_goes_into_a_hole():
    frame = Part("frame", [(0, 0), (400, 0), (400, 400), (0, 400)],
                 holes=[[(50, 50), (350, 50), (350, 350), (50, 350)]])
    plate = Part("plate", SQUARE)

    plan = dunnock.nest([frame, plate], Sheet(500, 500), spacing_mm=5, edge_mm=5, search=False).highest_utilisation

    by_id = {p.part_id: p for _, p in all_placements(plan)}
    hx0, hy0, hx1, hy1 = box(by_id["frame"].holes[0])
    px0, py0, px1, py1 = box(by_id["plate"].outline)
    assert hx0 + 5 - TOLERANCE_MM <= px0 and px1 <= hx1 - 5 + TOLERANCE_MM
    assert hy0 + 5 - TOLERANCE_MM <= py0 and py1 <= hy1 - 5 + TOLERANCE_MM


def test_a_part_drawn_at_an_odd_angle_is_placed_by_its_turned_outline():
    turn = math.radians(30)
    bar = [(x * math.cos(turn) - y * math.sin(turn), x * math.sin(turn) + y * math.cos(turn))
           for x, y in [(0, 0), (400, 0), (400, 60), (0, 60)]]

    plan = dunnock.nest([Part("bar", bar, quantity=10)], SHEET, spacing_mm=5, edge_mm=5,
                        search=False).highest_utilisation

    placed = all_placements(plan)
    assert len(placed) == 10 and any(p.rotation_deg % 90 for _, p in placed)
    for layout, p in placed:
        x0, y0, x1, y1 = box(p.outline)
        assert (x0, y0) == pytest.approx((p.x_mm, p.y_mm))
        assert x0 >= 5 - TOLERANCE_MM and x1 <= layout.sheet.length_mm - 5 + TOLERANCE_MM
        assert y0 >= 5 - TOLERANCE_MM and y1 <= layout.sheet.width_mm - 5 + TOLERANCE_MM


def test_the_same_input_gives_the_same_output():
    parts = [Part("l", [(0, 0), (200, 0), (200, 50), (50, 50), (50, 200), (0, 200)], quantity=12)]

    first = dunnock.nest(parts, SHEET, spacing_mm=5)
    second = dunnock.nest(parts, SHEET, spacing_mm=5)

    assert first.engine_output == second.engine_output


def test_without_search_the_preset_and_seed_change_nothing():
    parts = [Part("p", SQUARE, quantity=7)]

    plain = dunnock.nest(parts, SHEET, spacing_mm=5, search=False)
    thorough = dunnock.nest(parts, SHEET, spacing_mm=5, search=False, preset="thorough", seed=7)

    assert plain.engine_output == thorough.engine_output


def test_weights_need_a_thickness_and_a_density():
    parts = [Part("p", SQUARE, quantity=3)]

    weighed = dunnock.nest(parts, SHEET, spacing_mm=5, thickness_mm=2, density_g_cm3=7.85, search=False)
    unweighed = dunnock.nest(parts, SHEET, spacing_mm=5, search=False)

    assert weighed.highest_utilisation.sheet_kg == pytest.approx(1000 * 500 * 2 * 7.85 / 1e6)
    assert unweighed.highest_utilisation.sheet_kg is None


def test_a_part_larger_than_every_sheet_or_not_a_polygon_is_unplaced():
    big = Part("big", [(0, 0), (2000, 0), (2000, 100), (0, 100)], quantity=2)
    line = Part("line", [(0, 0), (100, 0)])

    plan = dunnock.nest([big, line, Part("p", SQUARE)], SHEET, spacing_mm=5, search=False).highest_utilisation

    assert plan.unplaced == {"big": 2, "line": 1}
    assert plan.stock_status == "parts_do_not_fit"
    assert [p.part_id for _, p in all_placements(plan)] == ["p"]


def test_the_stock_plan_comes_when_stock_runs_short():
    big = [Part("p", [(0, 0), (900, 0), (900, 400), (0, 400)], quantity=3)]

    short = dunnock.nest(big, [Sheet(1000, 500, stock=1), Sheet(1000, 450)], spacing_mm=5, search=False)
    enough = dunnock.nest(big, Sheet(1000, 500, stock=3), spacing_mm=5, search=False)

    assert short.highest_utilisation.stock_status == "must_order"
    assert short.stock is not None and short.plans[-1] is short.stock
    assert enough.stock is None and enough.highest_utilisation.stock_status == "stock_suffices"


def test_planned_start_order_puts_the_earliest_part_first():
    late = Part("late", [(0, 0), (950, 0), (950, 450), (0, 450)], planned_start=date(2027, 3, 1))
    early = Part("early", [(0, 0), (900, 0), (900, 400), (0, 400)], planned_start=date(2027, 1, 1))

    result = dunnock.nest([late, early], SHEET, spacing_mm=5, search=False)

    assert result.highest_utilisation.sheets[0].placements[0].part_id == "late"
    assert result.planned_start_order.sheets[0].placements[0].part_id == "early"


@pytest.mark.parametrize("make", [
    lambda: Part("p", [(0, 0), (1, 0), (math.nan, 1)]),
    lambda: Part("p", [(0, 0), (1, 0), (1,)]),
    lambda: Part("", SQUARE),
    lambda: Part("p", SQUARE, quantity=-1),
    lambda: Part("p", SQUARE, planned_start="2027-01-01"),
    lambda: Sheet(0, 500),
    lambda: dunnock.nest([Part("p", SQUARE), Part("p", SQUARE)], SHEET, spacing_mm=5),
    lambda: dunnock.nest([Part("p", SQUARE)], [], spacing_mm=5),
    lambda: dunnock.nest([Part("p", SQUARE)], SHEET, spacing_mm=0),
    lambda: dunnock.nest([Part("p", SQUARE)], SHEET, spacing_mm=5, rotations=(0, 90)),
    lambda: dunnock.nest([Part("p", SQUARE)], SHEET, spacing_mm=5, density_g_cm3=7.85),
    lambda: dunnock.nest([Part("p", SQUARE)], SHEET, spacing_mm=5, preset="slow"),
    lambda: dunnock.nest([Part("p", SQUARE)], SHEET, spacing_mm=5, seed=-1),
    lambda: dunnock.nest([Part("p", SQUARE)], SHEET, spacing_mm=5, seed=2**64),
])
def test_an_input_the_engine_does_not_accept_raises(make):
    with pytest.raises(InvalidInputError):
        make()


def test_a_missing_library_raises_engine_error(monkeypatch, tmp_path):
    monkeypatch.setenv("DUNNOCK_LIBRARY", str(tmp_path / "missing.so"))
    dunnock._engine._library.cache_clear()
    try:
        with pytest.raises(dunnock.EngineError):
            dunnock.nest([Part("p", SQUARE)], SHEET, spacing_mm=5)
    finally:
        dunnock._engine._library.cache_clear()
