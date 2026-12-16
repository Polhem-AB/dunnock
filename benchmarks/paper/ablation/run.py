"""Runs builds of dunnock on the benchmark instances with the harness's own input, measure and checker.

    python run.py CHECKOUT INSTANCES LIBRARY_DIR OUT.jsonl [--variants a,b] [--preset fast] [--seeds 0,1,2,3,4]
                  [--cases public|held-out|name,..] [--jobs N]

CHECKOUT is a checkout of github.com/Polhem-AB/dunnock, INSTANCES a folder with public/ and held-out/ as
benchmarks/Dockerfile makes it, LIBRARY_DIR the output of build.sh. One row per run is appended to OUT.jsonl; a
run already there is skipped. The variant "first-layout" is the release build with the search switched off in the
input (its seed changes nothing, so it runs once per instance).

The engine stops on a count of work, so the lengths do not depend on the machine or on how many runs share it.
Needs shapely (the harness's checker).
"""
import argparse
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

VARIANTS = ("release", "no-beam", "no-squeeze", "no-compaction", "coarse-outlines", "first-layout")


def load(checkout, instances, library):
    os.environ["DUNNOCK_BENCH_INSTANCES"] = str(instances)
    os.environ["DUNNOCK_LIBRARY"] = str(library)
    for folder in ("python", "bench", "benchmarks"):
        sys.path.insert(0, str(Path(checkout) / folder))
    import harness
    return harness


def library_of(library_dir, variant):
    name = "release" if variant == "first-layout" else variant
    (path,) = Path(library_dir).glob(f"libdunnock-{name}.*")
    return path


def one(checkout, instances, library_dir, variant, preset, case, seed, layout):
    """One run in this process: the lines of harness.run_dunnock and harness.one_run."""
    from shapely.affinity import rotate, translate

    h = load(checkout, instances, library_of(library_dir, variant))
    parts, angles = h.instance(case)
    data = h.engine_input(parts, h.SHEET, angles, straighten=False, search=variant != "first-layout", preset=preset,
                          seed=seed)
    text, seconds = h.compute(data)
    plan = next(p for p in json.loads(text) if p["strategy"] == "highest_utilisation")
    index = {p.id: i for i, p in enumerate(parts)}
    sheets = []
    for placed_sheet in plan["sheets"]:
        placed = []
        for p in placed_sheet["placements"]:
            i = index[p["part_id"]]
            shape = rotate(h.solid(parts[i]), p["rotation_deg"], origin=(0, 0))
            low_x, low_y = shape.bounds[:2]
            placed.append((i, translate(shape, p["x_mm"] - low_x, p["y_mm"] - low_y)))
        sheets.append(placed)
    last = min(max(shape.bounds[2] for _, shape in s) for s in sheets) + h.EDGE
    row = {"case": case, "tool": "dunnock", "variant": variant, "preset": preset, "seed": seed,
           "fault": h.check(parts, sheets, h.SHEET.length_mm), "sheets": len(sheets),
           "sheet_lengths": len(sheets) - 1 + last / h.SHEET.length_mm, "seconds": seconds}
    if layout:
        row["layout"] = [[{"part": i, "exterior": [[round(x, 4), round(y, 4)] for x, y in shape.exterior.coords[:-1]],
                           "holes": [[[round(x, 4), round(y, 4)] for x, y in hole.coords[:-1]]
                                     for hole in shape.interiors]} for i, shape in s] for s in sheets]
    return row


def main():
    if sys.argv[1:2] == ["one"]:
        a = json.loads(sys.argv[2])
        print(json.dumps(one(**a)))
        return
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("checkout")
    parser.add_argument("instances")
    parser.add_argument("library_dir")
    parser.add_argument("out", type=Path)
    parser.add_argument("--variants", default=",".join(VARIANTS))
    parser.add_argument("--preset", default="fast")
    parser.add_argument("--seeds", default="0,1,2,3,4")
    parser.add_argument("--cases", default="public,held-out")
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--layout", action="store_true", help="keep the placed outlines in each row")
    a = parser.parse_args()
    sys.path.insert(0, str(Path(a.checkout) / "benchmarks"))
    from score import HELD_OUT, PUBLIC
    cases = a.cases.replace("held-out", ",".join(HELD_OUT)).replace("public", ",".join(PUBLIC)).split(",")
    done = set()
    if a.out.exists():
        done = {(r["variant"], r["preset"], r["case"], r["seed"])
                for r in map(json.loads, a.out.read_text().splitlines())}
    todo = [(v, a.preset, c, s) for v in a.variants.split(",") for c in cases
            for s in ([0] if v == "first-layout" else [int(x) for x in a.seeds.split(",")])]
    todo = [t for t in todo if t not in done]
    print(f"{len(todo)} runs to do ({len(done)} already in {a.out})", flush=True)

    def run(job):
        variant, preset, case, seed = job
        spec = dict(checkout=a.checkout, instances=a.instances, library_dir=a.library_dir, variant=variant,
                    preset=preset, case=case, seed=seed, layout=a.layout)
        done_run = subprocess.run([sys.executable, __file__, "one", json.dumps(spec)], capture_output=True, text=True)
        try:
            return json.loads(done_run.stdout)
        except json.JSONDecodeError:
            return {"case": case, "tool": "dunnock", "variant": variant, "preset": preset, "seed": seed,
                    "error": done_run.stderr[-300:]}

    with ThreadPoolExecutor(a.jobs) as pool, a.out.open("a") as sink:
        for n, future in enumerate(as_completed([pool.submit(run, job) for job in todo]), 1):
            row = future.result()
            sink.write(json.dumps(row) + "\n")
            sink.flush()
            outcome = row.get("error") or row.get("fault") or f"{row['sheet_lengths']:.6f}"
            print(f"[{n}/{len(todo)}] {row['variant']:15} {row['case']:9} seed {row['seed']}: {outcome}", flush=True)


if __name__ == "__main__":
    main()
