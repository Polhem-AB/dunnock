"""Straightening (docs/engine.md "Odd-angle normalisation"): with quarter turns, a part drawn at an angle is first
turned to its minimum-area bounding rectangle when that is at least 1 % smaller than its axis-parallel box, and a
placement's rotation_deg is the quarter turn plus that angle. The packed outline holds the exactly turned part, so
a reader that turns the drawn part by rotation_deg in floating point keeps the full spacing: these tests measure it
in the reader's geometry, without the 4 µm allowance that round joins need between curved outlines."""

from __future__ import annotations

import math

import dunnock
from checker import place

SPACING = 5.0
SHEET = dunnock.Sheet(2500.0, 1250.0)


def drawn_at(points, angle_deg):
    a = math.radians(angle_deg)
    c, s = math.cos(a), math.sin(a)
    return tuple((x * c - y * s, x * s + y * c) for x, y in points)


def rect(w, h):
    return ((0.0, 0.0), (w, 0.0), (w, h), (0.0, h))


def bars(rotations, angle: float = 30.0, quantity: int = 40) -> dunnock.Result:
    return dunnock.nest([dunnock.Part("bar", drawn_at(rect(400.0, 60.0), angle), quantity)], SHEET,
                        spacing_mm=SPACING, edge_mm=5.0, rotations=rotations, remnant_min_mm=300.0)


def _segment_distance(p, a, b) -> float:
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = dx * dx + dy * dy
    t = max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / length)) if length else 0.0
    return math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy)


def distance(first, second) -> float:
    """The distance between two convex polygons that do not overlap (vertex to edge, both ways)."""
    return min(_segment_distance(p, ring[i], ring[(i + 1) % len(ring)])
               for points, ring in ((first, second), (second, first)) for p in points for i in range(len(ring)))


def test_a_bar_drawn_at_30_degrees_is_turned_by_minus_30_with_quarter_turns():
    rotations = {p.rotation_deg for layout in bars((0, 90, 180, 270)).highest_utilisation.sheets
                 for p in layout.placements}
    assert rotations and all(isinstance(r, float) for r in rotations)
    # A quarter turn minus 30°, at 1e-6° (the hull edge is the drawn bar's side rounded to 1 µm).
    assert all(abs((r + 30.0) % 90.0) < 1e-4 or abs((r + 30.0) % 90.0 - 90.0) < 1e-4 for r in rotations), rotations
    assert all(0 <= r < 360 and abs(r * 1e6 - round(r * 1e6)) < 1e-3 for r in rotations)


def test_with_half_turns_or_no_turns_a_bar_drawn_at_an_angle_is_not_turned():
    for rotations in ((0, 180), (0,)):
        for plan in bars(rotations).plans:
            got = {p.rotation_deg for layout in plan.sheets for p in layout.placements}
            assert got <= set(rotations) and all(isinstance(r, int) for r in got), (rotations, got)


def test_straightening_saves_sheets_for_bars_drawn_at_an_angle():
    straightened = bars((0, 90, 180, 270), quantity=120).highest_utilisation
    kept = bars((0, 180), quantity=120).highest_utilisation
    assert straightened.utilisation > kept.utilisation
    assert len(straightened.sheets) <= len(kept.sheets)


def test_turned_bars_keep_the_full_spacing_in_the_reader_s_geometry():
    """Straight edges: the engine keeps spacing + 2 µm between its packed outlines, and the exactly turned bar lies
    inside its packed outline, so the reader's bars are at least the spacing apart."""
    for angle in (30.0, 17.3, 41.0):
        for layout in bars((0, 90, 180, 270), angle=angle).highest_utilisation.sheets:
            placed = [place(p)[0] for p in layout.placements]
            assert len(placed) > 1
            for i, a in enumerate(placed):
                for b in placed[i + 1:]:
                    if (max(x for x, _ in a) + 2 * SPACING < min(x for x, _ in b)
                            or max(x for x, _ in b) + 2 * SPACING < min(x for x, _ in a)
                            or max(y for _, y in a) + 2 * SPACING < min(y for _, y in b)
                            or max(y for _, y in b) + 2 * SPACING < min(y for _, y in a)):
                        continue
                    assert distance(a, b) >= SPACING, (angle, distance(a, b))
            for points in placed:
                assert min(x for x, _ in points) >= 5.0 and min(y for _, y in points) >= 5.0
                assert max(x for x, _ in points) <= 2500.0 - 5.0 and max(y for _, y in points) <= 1250.0 - 5.0


def test_a_part_not_1_percent_smaller_turned_is_not_turned():
    """A right triangle drawn on its legs: its hypotenuse rectangle has the same area as its box."""
    triangle = dunnock.Part("t", ((0.0, 0.0), (500.0, 0.0), (0.0, 300.0)), 10)
    result = dunnock.nest([triangle], SHEET, spacing_mm=SPACING, edge_mm=5.0, remnant_min_mm=300.0)
    rotations = {p.rotation_deg for plan in result.plans for layout in plan.sheets for p in layout.placements}
    assert rotations <= {0, 90, 180, 270}
