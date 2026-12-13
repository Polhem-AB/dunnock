"""Synthetic benchmark cases: parts in holes, irregular shapes, a large mixed job and many part types.

    python bench/nest_bench.py [--preset fast|balanced|thorough] [--seed N] [--match TEXT]

Prints one line per case: sheets, utilisation, placed/total, nested (parts lying inside another part's bounding
box), seconds, and three neutral measures (see neutral()). Curves have the vertex density of a 0.01 mm chord
tolerance, so a 300 mm circle has 273 vertices. tests/test_golden.py uses cases() as its inputs.
"""

from __future__ import annotations

import argparse
import math
import random
import time
from datetime import date, timedelta

import dunnock

SETTINGS = {"spacing_mm": 5.0, "edge_mm": 5.0, "rotations": (0, 90, 180, 270), "remnant_min_mm": 300.0,
            "thickness_mm": 2.0, "density_g_cm3": 7.85}
SHEET = dunnock.Sheet(2500.0, 1250.0)
BIG = dunnock.Sheet(3000.0, 1500.0)


# ---------------------------------------------------------------- shapes (outline, holes), any coordinates

def circle(d, cx=None, cy=None, tol=0.01):
    r = d / 2
    cx, cy = r if cx is None else cx, r if cy is None else cy
    n = max(8, math.ceil(math.pi / math.acos(1 - tol / r)))
    return [(cx + r * math.cos(2 * math.pi * i / n), cy + r * math.sin(2 * math.pi * i / n)) for i in range(n)]


def rect(w, h, x=0.0, y=0.0):
    return [(x, y), (x + w, y), (x + w, y + h), (x, y + h)]


def ell(w, h, arm):
    return [(0, 0), (w, 0), (w, arm), (arm, arm), (arm, h), (0, h)]


def tee(w, h, bar, stem):
    a = (w - stem) / 2
    return [(0, 0), (w, 0), (w, bar), (a + stem, bar), (a + stem, h), (a, h), (a, bar), (0, bar)]


def triangle(w, h):
    return [(0, 0), (w, 0), (0, h)]


def sector(r_out, r_in, sweep_deg, tol=0.01):
    """A ring sector: two arcs joined by two straight ends."""
    sweep = math.radians(sweep_deg)

    def arc(r):
        n = max(2, math.ceil(sweep / (2 * math.acos(1 - tol / r))))
        return [(r * math.cos(sweep * i / n), r * math.sin(sweep * i / n)) for i in range(n + 1)]

    return arc(r_out) + arc(r_in)[::-1]


def channel(w, h, slot_w, slot_d):
    a = (w - slot_w) / 2
    return [(0, 0), (w, 0), (w, h), (a + slot_w, h), (a + slot_w, h - slot_d), (a, h - slot_d), (a, h), (0, h)]


def diagonal_bar(length, width, angle_deg):
    a = math.radians(angle_deg)
    c, s = math.cos(a), math.sin(a)
    return [(x * c - y * s, x * s + y * c) for x, y in rect(length, width)]


def ring(d_out, d_in):
    return circle(d_out), [circle(d_in, d_out / 2, d_out / 2)]


def frame(w, h, border):
    return rect(w, h), [rect(w - 2 * border, h - 2 * border, border, border)]


def part(name, shape, quantity, planned=None):
    """The shape moved so its bounding-box minimum is the origin, rounded to 1e-6 mm."""
    outline, holes = shape if isinstance(shape, tuple) else (shape, [])
    low_x, low_y = min(x for x, _ in outline), min(y for _, y in outline)

    def moved(points):
        return tuple((round(x - low_x, 6) + 0.0, round(y - low_y, 6) + 0.0) for x, y in points)

    return dunnock.Part(name, moved(outline), quantity, tuple(moved(h) for h in holes), planned)


# ---------------------------------------------------------------- the large mixed job

def mixed_job(scale):
    """36 part types (about 12,700 parts at scale 1), three formats with too little stock (so the stock plan runs
    too), planned dates on every other type."""
    shapes = [
        rect(300, 150), rect(420, 260), rect(180, 90), rect(650, 320), rect(95, 60), rect(240, 240),
        ell(400, 400, 100), ell(300, 220, 70), ell(520, 180, 60), ell(160, 160, 40),
        tee(400, 300, 100, 100), tee(260, 200, 60, 80), tee(180, 320, 70, 60),
        triangle(500, 300), triangle(260, 260), triangle(380, 120), triangle(140, 200),
        sector(400, 250, 90), sector(300, 220, 120), sector(220, 120, 60),
        circle(120), circle(200), circle(300),
        ring(320, 180), ring(480, 330), ring(220, 110),
        frame(600, 400, 50), frame(360, 260, 40),
        channel(300, 200, 180, 150), channel(220, 260, 120, 200), channel(460, 160, 340, 110),
        diagonal_bar(400, 60, 30), diagonal_bar(280, 40, 45), rect(800, 70), rect(140, 110), rect(60, 45),
    ]
    start = date(2026, 12, 1)
    parts = tuple(
        part(f"op-{i:02d}", shape, max(1, round(353 * scale)), start + timedelta(days=i % 9) if i % 2 else None)
        for i, shape in enumerate(shapes))
    sheets = (dunnock.Sheet(2500.0, 1250.0, 40), dunnock.Sheet(3000.0, 1500.0, 15), dunnock.Sheet(2000.0, 1000.0))
    return parts, sheets


def star(rng):
    """A random star-like polygon: 5 to 60 vertices at even angles, each at 50-100 % of the radius, inside a
    40-500 x 40-400 mm box."""
    n = rng.randint(5, 60)
    w, h = rng.uniform(40, 500), rng.uniform(40, 400)
    radii = [rng.uniform(0.5, 1.0) for _ in range(n)]
    return [(w / 2 * (1 + r * math.cos(2 * math.pi * i / n)), h / 2 * (1 + r * math.sin(2 * math.pi * i / n)))
            for i, r in enumerate(radii)]


def many_types(types, quantity):
    """Many part types, few of each: random star-like polygons, random.Random(3), three formats."""
    rng = random.Random(3)
    parts = tuple(part(f"t-{i:03d}", star(rng), quantity) for i in range(types))
    sheets = (dunnock.Sheet(2500.0, 1250.0, 5), dunnock.Sheet(3000.0, 1500.0, 2), dunnock.Sheet(2000.0, 1000.0))
    return parts, sheets


def cases():
    """(name, parts, sheets, count nested) per case."""
    yield "L-bracket 400x400 arm 100 x60", (part("L", ell(400, 400, 100), 60),), (SHEET,), False
    yield "right triangle 500x300 x60", (part("tri", triangle(500, 300), 60),), (SHEET,), False
    yield "ring sector R400/R250 90deg x60", (part("sec", sector(400, 250, 90), 60),), (SHEET,), False
    yield "bar 400x60 drawn at 30deg x120", (part("bar", diagonal_bar(400, 60, 30), 120),), (SHEET,), False
    # A bar fits in the open slot of each channel (no closed hole): 40 + 40.
    yield "U-channel 300x200 + bar 165x100 in slot", (
        part("U", channel(300, 200, 180, 150), 40), part("bar", rect(165, 100), 40)), (SHEET,), True
    # Four 240x140 plates fit in each frame's 500x300 hole: 18 frames + 72 plates (2 sheets when all nest).
    yield "frame 600x400 + 4 plates per hole", (
        part("frame", frame(600, 400, 50), 18), part("plate", rect(240, 140), 72)), (SHEET,), True
    # Three levels, loose: ring 600/400 > ring 300/160 > disc 110 (2 sheets when all nest).
    yield "3 levels loose: 600/400 > 300/160 > 110", (
        part("A", ring(600, 400), 16), part("B", ring(300, 160), 16), part("C", circle(110), 16)), (SHEET,), True
    # Three levels, snug: each inner part is 10 mm smaller than its hole, so it fits only centred.
    yield "3 levels snug: 600/400 > 380/200 > 180", (
        part("A", ring(600, 400), 16), part("B", ring(380, 200), 16), part("C", circle(180), 16)), (SHEET,), True
    yield "disc 300 (273 vertices) x200", (part("disc", circle(300), 200),), (SHEET,), False
    yield "small plate 30x20 x6000", (part("small", rect(30, 20), 6000),), (BIG,), False
    parts, sheets = mixed_job(0.125)
    yield "mixed job 36 types, 1/8 scale", parts, sheets, False
    parts, sheets = mixed_job(1.0)
    yield "mixed job 36 types, full scale", parts, sheets, False
    parts, sheets = many_types(120, 10)
    yield "many types: 120 stars x10", parts, sheets, False
    parts, sheets = many_types(300, 3)
    yield "many types: 300 stars x3", parts, sheets, False
    parts, sheets = many_types(200, 3)
    yield "many types: 200 stars x3", parts, sheets, False
    parts, sheets = many_types(160, 5)
    yield "many types: 160 stars x5", parts, sheets, False


def run(parts, sheets, **settings) -> dunnock.Result:
    """One case with the bench's settings; `settings` overrides them (for example preset or seed)."""
    return dunnock.nest(parts, sheets, **{**SETTINGS, **settings})


def nested_count(plan):
    """Placements whose bounding box lies inside another placement's bounding box on the same sheet."""
    total = 0
    for layout in plan.sheets:
        boxes = []
        for placement in layout.placements:
            xs, ys = [x for x, _ in placement.outline], [y for _, y in placement.outline]
            boxes.append((min(xs), min(ys), max(xs), max(ys)))
        for i, a in enumerate(boxes):
            total += any(i != j and b[0] < a[0] and b[1] < a[1] and a[2] < b[2] and a[3] < b[3]
                         for j, b in enumerate(boxes))
    return total


def area_of(points):
    points = list(points)
    return abs(sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))) / 2


def neutral(plan):
    """(sheet lengths, neutral density, fullest sheet) of a plan.

    Sheet lengths: the sheets but the emptiest, plus the emptiest sheet's used length (its rightmost part and the
    edge distance) over its length: the strip-packing objective, what lies to the right being remnant. Neutral
    density: the part area (outline less holes) over the sheets' width times that used length. Fullest sheet: the
    largest part area over sheet area of one sheet."""
    used, areas = [], []
    for layout in plan.sheets:
        right = max((x for p in layout.placements for x, _ in p.outline), default=0.0)
        used.append((right + SETTINGS["edge_mm"]) / layout.sheet.length_mm)
        areas.append(sum(area_of(p.part.outline) - sum(area_of(h) for h in p.part.holes) for p in layout.placements))
    if not used:
        return 0.0, 0.0, 0.0
    last = min(range(len(used)), key=used.__getitem__)
    material = sum(layout.sheet.width_mm * layout.sheet.length_mm * (used[i] if i == last else 1.0)
                   for i, layout in enumerate(plan.sheets))
    fullest = max(a / (layout.sheet.width_mm * layout.sheet.length_mm) for a, layout in zip(areas, plan.sheets))
    return len(used) - 1 + used[last], sum(areas) / material, fullest


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--preset", default="fast", choices=("fast", "balanced", "thorough"))
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--match", default="", help="run only the cases whose name contains this text")
    args = parser.parse_args()
    print(f"{'case':44s} {'sheets':>6s} {'util':>6s} {'placed':>11s} {'nested':>6s} {'sec':>7s} {'lengths':>8s} "
          f"{'density':>7s} {'fullest':>7s}")
    for name, parts, sheets, count_nested in cases():
        if args.match not in name:
            continue
        total = sum(p.quantity for p in parts)
        started = time.perf_counter()
        plan = run(parts, sheets, preset=args.preset, seed=args.seed).highest_utilisation
        seconds = time.perf_counter() - started
        placed = sum(len(layout.placements) for layout in plan.sheets)
        nested = str(nested_count(plan)) if count_nested else "-"
        lengths, density, fullest = neutral(plan)
        print(f"{name:44s} {len(plan.sheets):6d} {plan.utilisation:6.3f} {placed:5d}/{total:<5d} {nested:>6s} "
              f"{seconds:7.2f} {lengths:8.3f} {density:7.3f} {fullest:7.3f}")


if __name__ == "__main__":
    main()
