"""Writes the layouts and the collision-test geometry that figures.py draws.

    python make_layouts.py CHECKOUT INSTANCES LIBRARY_DIR [--stage CASE]

Dunnock's layouts are computed here with the builds of ablation/build.sh, through ablation/run.py (the benchmark
harness's own input and checker), at the fast preset and seed 0. The engine stops on counted work, so they are the
layouts of the benchmark rows. The other programs' layouts are not computed here: layouts/README.md says where
they come from. Needs shapely.
"""
import argparse
import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "ablation"))
import run  # noqa: E402

OUT = HERE / "layouts"
FRAMES = "frame 600x400 + 4 plates per hole"


def one(checkout, instances, library_dir, variant, case):
    h = run.load(checkout, instances, run.library_of(library_dir, variant))
    if case == "frames":  # the repository's own parts-in-holes case (bench/nest_bench.py)
        import nest_bench
        parts = next(parts for name, parts, _, _ in nest_bench.cases() if name == FRAMES)
        h.instance = lambda _name: (parts, (0, 90, 180, 270))
    row = run.one(checkout, instances, library_dir, variant, "fast", case, 0, True)
    if row["fault"]:
        raise SystemExit(f"{case} {variant}: {row['fault']}")
    return {"case": case, "tool": "dunnock", "variant": variant, "preset": "fast", "seed": 0,
            "sheet_lengths": row["sheet_lengths"], "seconds": row["seconds"], "sheets": row["layout"]}


def bracket():
    """A placed part A (an L), a part B, and the region of B's reference point where the two overlap: the
    Minkowski sum of A and -B, as the union of the sums of A's convex pieces. The core and outer polygons are that
    region moved in and out by a width chosen to be seen; the engine's come from simplified outlines."""
    from shapely.geometry import MultiPoint, Polygon
    from shapely.ops import unary_union

    pieces = [[(0, 0), (200, 0), (200, 80), (0, 80)], [(0, 80), (80, 80), (80, 200), (0, 200)]]
    b = [(0, 0), (90, 0), (60, 60), (0, 40)]
    true = unary_union([MultiPoint([(ax - bx, ay - by) for ax, ay in piece for bx, by in b]).convex_hull
                        for piece in pieces])
    band = 9
    outer, core = true.buffer(band, join_style=2), true.buffer(-band, join_style=2)
    a = unary_union([Polygon(p) for p in pieces])
    at = (86, 86)
    apart = Polygon([(x + at[0], y + at[1]) for x, y in b]).distance(a)
    assert apart > 0 and outer.contains(Polygon(b).centroid.__class__(*at)) and not core.contains(
        Polygon(b).centroid.__class__(*at))

    def ring(polygon):
        return [[round(x, 2), round(y, 2)] for x, y in polygon.exterior.coords[:-1]]

    return {"a": ring(a), "b": b, "b_at": list(at), "true": ring(true), "outer": ring(outer), "core": ring(core),
            "points": [[40, 60], list(at), [130, 150]], "band": band}


def main():
    if sys.argv[1:2] == ["one"]:
        print(json.dumps(one(**json.loads(sys.argv[2]))))
        return
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("checkout")
    parser.add_argument("instances")
    parser.add_argument("library_dir")
    parser.add_argument("--stage", help="the instance of the stages figure")
    a = parser.parse_args()
    OUT.mkdir(exist_ok=True)
    jobs = [("gardeyn7-dunnock", "release", "gardeyn7"), ("gardeyn9-dunnock", "release", "gardeyn9"),
            ("frames-dunnock", "release", "frames")]
    if a.stage:
        jobs += [(f"{a.stage}-dunnock-{v}", v, a.stage) for v in ("first-layout", "no-squeeze", "release")]
    for name, variant, case in jobs:
        spec = dict(checkout=a.checkout, instances=a.instances, library_dir=a.library_dir, variant=variant, case=case)
        done = subprocess.run([sys.executable, __file__, "one", json.dumps(spec)], capture_output=True, text=True)
        if done.returncode:
            raise SystemExit(done.stderr[-600:])
        (OUT / f"{name}.json").write_text(done.stdout)
        row = json.loads(done.stdout)
        print(f"{name}: {row['sheet_lengths']:.6f} sheet lengths, {len(row['sheets'])} sheets, {row['seconds']:.1f} s")
    (OUT / "bracket.json").write_text(json.dumps(bracket()) + "\n")
    print("bracket.json")


if __name__ == "__main__":
    main()
