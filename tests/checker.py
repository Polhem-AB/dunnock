"""An independent check of placed parts: each part is placed by the documented transform and measured with
manifold3d, not with the engine's own geometry (Clipper2 in integers)."""

from __future__ import annotations

import math

import pytest

#: Round joins lie up to 2 µm inside the arc, so the engine keeps placed outlines the spacing minus 4 µm apart.
TOLERANCE_MM = 0.004
_QUARTER_TURNS = {
    0: lambda a, b: (a, b),
    90: lambda a, b: (-b, a),
    180: lambda a, b: (-a, -b),
    270: lambda a, b: (b, -a),
}


def _turn(rotation: float):
    if rotation in _QUARTER_TURNS:
        return _QUARTER_TURNS[rotation]
    c, s = math.cos(math.radians(rotation)), math.sin(math.radians(rotation))
    return lambda a, b: (a * c - b * s, a * s + b * c)


def place(placement) -> tuple[list[tuple[float, float]], list[list[tuple[float, float]]]]:
    """The placed outline and holes: the part turned by rotation_deg about the origin (quarter turns exactly), then
    moved so that the outline's bounding-box minimum lies at (x_mm, y_mm)."""
    turn = _turn(placement.rotation_deg)
    outline = [turn(x, y) for x, y in placement.part.outline]
    dx = placement.x_mm - min(x for x, _ in outline)
    dy = placement.y_mm - min(y for _, y in outline)
    holes = [[turn(x, y) for x, y in hole] for hole in placement.part.holes]
    return [(x + dx, y + dy) for x, y in outline], [[(x + dx, y + dy) for x, y in hole] for hole in holes]


def box(points) -> tuple[float, float, float, float]:
    return min(x for x, _ in points), min(y for _, y in points), max(x for x, _ in points), max(y for _, y in points)


def _manifold():
    return pytest.importorskip("manifold3d")


def solid(placement):
    """The placed part's material: its outline less its holes, as a manifold3d CrossSection."""
    manifold3d = _manifold()
    outline, holes = place(placement)
    shape = manifold3d.CrossSection([outline])
    return shape - manifold3d.CrossSection(holes) if holes else shape


def check_layouts(result, spacing_mm: float, edge_mm: float) -> int:
    """Raises AssertionError when two parts of a sheet are closer than the spacing, or a part is closer to a sheet
    edge than the edge distance (each less TOLERANCE_MM). A part in another part's hole is measured to the hole's
    edge. Returns the number of placements checked."""
    manifold3d = _manifold()
    half = (spacing_mm - TOLERANCE_MM) / 2
    edge = edge_mm - TOLERANCE_MM
    checked = 0
    for plan in result.plans:
        for index, layout in enumerate(plan.sheets):
            grown = []
            for placement in layout.placements:
                body = solid(placement)
                x0, y0, x1, y1 = body.bounds()
                where = f"{plan.strategy} sheet {index} {placement}"
                assert x0 >= edge and y0 >= edge, f"edge distance: {where}"
                assert x1 <= layout.sheet.length_mm - edge and y1 <= layout.sheet.width_mm - edge, f"edge distance: {where}"
                grown.append((body.offset(half, manifold3d.JoinType.Round, 2.0, 256), (x0, y0, x1, y1), where))
            for i, (a, box_a, where_a) in enumerate(grown):
                for b, box_b, where_b in grown[i + 1:]:
                    if (box_a[2] + 2 * half < box_b[0] or box_b[2] + 2 * half < box_a[0]
                            or box_a[3] + 2 * half < box_b[1] or box_b[3] + 2 * half < box_a[1]):
                        continue
                    overlap = (a ^ b).area()
                    assert overlap <= 1e-6, f"spacing: {where_a} and {where_b} ({overlap:.3g} mm² overlap)"
            checked += len(layout.placements)
    return checked


def placed_in_holes(plan) -> int:
    """The placements that lie wholly inside a hole of another placement on their sheet."""
    manifold3d = _manifold()
    count = 0
    for layout in plan.sheets:
        placed = [place(p) for p in layout.placements]
        holes = [(index, manifold3d.CrossSection([hole])) for index, (_, rings) in enumerate(placed) for hole in rings]
        for index, (outline, _) in enumerate(placed):
            shape = manifold3d.CrossSection([outline])
            count += any(other != index and (shape - hole).area() < 1e-9 for other, hole in holes)
    return count
