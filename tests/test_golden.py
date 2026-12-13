"""Golden bytes: the sha256 of the engine's output for fixed inputs (golden.json).

The CI runs this file on every platform it builds a wheel for. A digest that differs is reported with the
platform and compiler, and fails the build.

Record every digest after an intended engine change, from the reference build, in one process (no -n):
    DUNNOCK_WRITE_GOLDEN=1 python -m pytest tests/test_golden.py
"""

from __future__ import annotations

import hashlib
import importlib.util
import json
import os
import platform
import random
from datetime import date, timedelta
from pathlib import Path

import pytest

import dunnock
from test_cases import CASES, parts_of

GOLDEN_PATH = Path(__file__).with_name("golden.json")
GOLDEN = json.loads(GOLDEN_PATH.read_text(encoding="utf-8"))
BENCH_PATH = Path(__file__).resolve().parents[1] / "bench" / "nest_bench.py"
#: The full-scale mixed job and the many-types inputs take too long for every platform's test run.
SLOW = ("full scale", "many types")
ROTATIONS = {"90": (0, 90, 180, 270), "180": (0, 180), "0": (0,)}
WRITE = bool(os.environ.get("DUNNOCK_WRITE_GOLDEN"))


def _bench():
    spec = importlib.util.spec_from_file_location("nest_bench", BENCH_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


bench = _bench()
BENCH_CASES = {name: (parts, sheets) for name, parts, sheets, _ in bench.cases() if not any(s in name for s in SLOW)}


def digest(result: dunnock.Result) -> str:
    return hashlib.sha256(result.engine_output.encode("utf-8")).hexdigest()


def record(*keys, value: str) -> None:
    """Writes `value` into golden.json at `keys` (DUNNOCK_WRITE_GOLDEN)."""
    golden = json.loads(GOLDEN_PATH.read_text(encoding="utf-8"))
    table = golden
    for key in keys[:-1]:
        table = table[key]
    table[keys[-1]] = value
    GOLDEN_PATH.write_text(json.dumps(golden, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")


def where() -> str:
    info = dunnock.build_info()
    return f"{platform.system()} {platform.machine()}, {info['compiler']}, dunnock {info['version']}"


@pytest.mark.parametrize("name", sorted(BENCH_CASES))
def test_a_bench_case_gives_its_golden_bytes(name):
    table = GOLDEN["bench"]
    parts, sheets = BENCH_CASES[name]
    got = digest(bench.run(parts, sheets, preset=table["preset"], seed=table["seed"]))
    if WRITE:
        record("bench", "sha256", name, value=got)
        return
    want = table["sha256"].get(name)
    assert want is not None, f"golden.json has no digest for {name!r}; it gives {got} on {where()}"
    assert got == want, f"{name!r} gives {got} on {where()}; golden.json has {want}"


# Rectangles without holes take neither the true-shape fill nor the search, so no preset changes their results. A
# deliberate change to how rectangles are placed records new values.

def random_rectangles():
    """Three inputs per rotation setting, from random.Random(7)."""
    rng = random.Random(7)
    for setting, rotations in ROTATIONS.items():
        for k in range(3):
            # A generator: each size is drawn just before its quantity, in this order.
            sizes = ((round(rng.uniform(20, 900), 3), round(rng.uniform(20, 600), 3))
                     for _ in range(rng.randint(3, 25)))
            parts = [dunnock.Part(f"r{i}", ((0.0, 0.0), (w, 0.0), (w, h), (0.0, h)), rng.randint(1, 40))
                     for i, (w, h) in enumerate(sizes)]
            sheets = [dunnock.Sheet(2500.0, 1250.0, 3, "a"), dunnock.Sheet(3000.0, 1500.0, 0, "b")]
            yield setting, k, parts, sheets, rotations


def test_random_rectangles_keep_their_bytes():
    for setting, k, parts, sheets, rotations in random_rectangles():
        result = dunnock.nest(parts, sheets, spacing_mm=5.0, edge_mm=5.0, rotations=rotations,
                              remnant_min_mm=300.0, thickness_mm=2.0, density_g_cm3=7.85)
        if WRITE:
            record("rectangles", setting, k, value=digest(result))
            continue
        assert digest(result) == GOLDEN["rectangles"][setting][k], f"rotation {setting} input {k} on {where()}"


class Numbers:
    """A fixed pseudo-random sequence (a linear congruential generator), the same on every Python."""

    def __init__(self, seed: int):
        self.state = seed

    def below(self, bound: int) -> int:
        self.state = (self.state * 6364136223846793005 + 1442695040888963407) % 2**64
        return (self.state >> 33) % bound

    def pick(self, values):
        return values[self.below(len(values))]

    def between(self, low: float, high: float, places: int) -> float:
        return round(low + (high - low) * self.below(10**6) / 10**6, places)


def generated(numbers: Numbers) -> tuple[list, list, dict]:
    """Rectangles only, over every rotation setting and several spacings, edge distances, formats, stocks and
    planned dates. The draws come in a fixed order: changing it changes the inputs."""
    def rectangle():
        w = numbers.between(20, 600, numbers.pick([0, 1, 3]))
        h = numbers.between(20, 400, numbers.pick([0, 1, 3]))
        return ((0.0, 0.0), (w, 0.0), (w, h), (0.0, h))

    parts = [dunnock.Part(f"op-{index}", rectangle(), numbers.pick([1, 1, 2, 3, 5, 8, 20]), (),
                          date(2026, 12, 1) + timedelta(days=numbers.below(20)) if numbers.below(10) < 6 else None)
             for index in range(1 + numbers.below(10))]
    sizes = [(2500.0, 1250.0), (3000.0, 1500.0), (2000.0, 1000.0), (1000.0, 500.0), (4000.0, 2000.0)]
    first = numbers.below(len(sizes))
    # No stock and stock 0 are the same to the engine; the draw keeps its six choices.
    sheets = [dunnock.Sheet(*sizes[(first + index) % len(sizes)], numbers.pick([None, 0, 1, 2, 5, 50]) or 0,
                            f"f-{index}")
              for index in range(1 + numbers.below(3))]
    settings = {"spacing_mm": numbers.pick([0.5, 2.0, 2.5, 5.0, 5.001, 8.0, 12.0]),
                "edge_mm": numbers.pick([0.0, 2.0, 5.0, 10.0, 20.0]),
                "rotations": ROTATIONS[numbers.pick(["90", "90", "180", "0"])],
                "remnant_min_mm": numbers.pick([0.0, 300.0, 500.0])}
    # Without a density the thickness enters nothing, so it is left out.
    thickness, density = numbers.pick([1.0, 2.0, 3.0]), numbers.pick([None, 7.9, 2.7])
    if density is not None:
        settings.update(thickness_mm=thickness, density_g_cm3=density)
    return parts, sheets, settings


def is_rectangle(points) -> bool:
    """Four corners joined by axis-parallel sides."""
    points = [(float(x), float(y)) for x, y in points]
    xs, ys = {x for x, _ in points}, {y for _, y in points}
    return len(points) == 4 and len(xs) == 2 and len(ys) == 2 and len(set(points)) == 4 and all(
        (a[0] == b[0]) != (a[1] == b[1]) for a, b in zip(points, points[1:] + points[:1], strict=True))


def rectangle_jobs():
    """cases.json's valid cases of rectangles without holes, then 150 generated ones."""
    for case in CASES:
        if "error" in case["expect"] or any(p.get("holes") or not is_rectangle(p["outline"]) for p in case["parts"]):
            continue
        sheets = [dunnock.Sheet(s["length_mm"], s["width_mm"], s.get("stock", 0), s["id"]) for s in case["sheets"]]
        yield parts_of(case), sheets, case["settings"]
    numbers = Numbers(20261129)
    for _ in range(150):
        yield generated(numbers)


def test_rectangle_jobs_keep_their_bytes():
    """One digest over every job's status byte (0) and output text."""
    total, placed = hashlib.sha256(), 0
    for parts, sheets, settings in rectangle_jobs():
        result = dunnock.nest(parts, sheets, **settings)
        total.update(b"\0" + result.engine_output.encode("utf-8") + b"\0")
        placed += sum(len(layout.placements) for plan in result.plans for layout in plan.sheets)
    assert placed > 10_000, f"the jobs must place parts for the digest to mean something ({placed})"
    if WRITE:
        record("rectangle_jobs", value=total.hexdigest())
        return
    assert total.hexdigest() == GOLDEN["rectangle_jobs"], f"{total.hexdigest()} on {where()}"
