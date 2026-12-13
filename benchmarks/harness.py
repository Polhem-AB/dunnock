"""The benchmark harness: dunnock and six other nesting programs on the same instances, under the same rules, with
one checker for every layout. It runs in the image that benchmarks/Dockerfile builds.

Every program gets the same parts, 2500 x 1250 mm sheets without a stock limit, 5 mm between parts, 5 mm to the
sheet edge, the instance's rotations and one thread. A public instance is scaled so that its strip height is
1230 mm. The checker (shapely) requires each part at least the edge distance inside its sheet, each pair of parts
on a sheet at least the spacing apart (a part inside another part's hole counts by its distance to the hole's
edge) and every copy of every part placed. Utilisation is the placed area (outline less holes) over the area of
the sheets used.

Sparrow packs one strip, not sheets: its row counts the strip's length in sheet lengths, a lower bound for a sheet
nester (cutting a strip into sheets would cut parts).

    python harness.py run OUT.jsonl [--tools T,..] [--cases C,..] [--levels 10,60,600] [--seeds S,..] [--jobs N]

runs groups of runs and appends one JSON row per run to OUT.jsonl. A group's runs share one machine one after the
other, between two runs of a calibration job, each in its own process under a 1800 s limit. A group already in
OUT.jsonl is skipped, so a stopped run continues where it stopped. Defaults: every tool, the 35 instances, the three
levels, seeds 0 to 4 for dunnock and 1 to 5 for the others (--seeds sets both), one group at a time.
"""
import argparse
import hashlib
import json
import os
import re
import resource
import signal
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from datetime import date
from pathlib import Path

from shapely import STRtree
from shapely.affinity import rotate, translate
from shapely.geometry import Polygon

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "bench"))
import dunnock  # noqa: E402
import nest_bench  # noqa: E402
from score import HELD_OUT, LEVELS, PUBLIC  # noqa: E402

SPACING = EDGE = 5.0
TOLERANCE = 0.01  # mm; dunnock keeps the spacing less 4 µm, the floating-point programs round at about 1e-6
SHEET = dunnock.Sheet(2500.0, 1250.0)
PUBLIC_HEIGHT_MM = 1230.0  # inside the sheet's 1240 mm between the edge distances
REMNANT_MM = 300.0
ROTATION_STEPS = {(0,): 0, (0, 180): 180, (0, 90, 180, 270): 90}
PRESETS = {"fast": 0, "balanced": 1, "thorough": 2}
TOOLS = ("dunnock", "ironnest", "sparrow", "packingsolver", "libnest2d", "deepnest", "svgnest")
SEEDS = {"dunnock": (0, 1, 2, 3, 4), "others": (1, 2, 3, 4, 5)}
LIBNEST2D_CONFIGS = ("nfp-firstfit", "nfp-firstfit-left", "nfp-djd-left", "bl-firstfit")
RUN_LIMIT_SECONDS = 1800
CALIBRATION = nest_bench.mixed_job(0.125)[0]  # the 36 part types of the mixed job at 1/8 scale, 1,584 parts

INSTANCES = Path(os.environ.get("DUNNOCK_BENCH_INSTANCES", "/opt/instances"))
SPARROW = "/opt/sparrow/target/release/sparrow"
SVGNEST = "/opt/svgnest"
DEEPNEST = "/opt/deepnest"
DEEPNEST_LIB = "/opt/deepnest-lib"
LIBNEST2D = "/opt/libnest2d/driver"


def instance(name):
    """(parts, rotations) of a public or held-out instance (one rotation set for all its parts)."""
    data = json.loads((INSTANCES / ("held-out" if name in HELD_OUT else "public") / f"{name}.json").read_text())
    scale = PUBLIC_HEIGHT_MM / data["strip_height"]
    angles = tuple(int(a) for a in data["items"][0]["orientation"]["rotation"]["angles"])
    parts = tuple(nest_bench.part(f"{name}-{item['id']}", [(x * scale, y * scale) for x, y in item["shape"]["data"]],
                                  item["demand"])
                  for item in data["items"])
    return parts, angles


def solid(part):
    return Polygon(part.outline, part.holes)


def outline(part):
    """The part's outline without a closing point."""
    points = list(part.outline)
    return points[:-1] if points[0] == points[-1] else points


# ---------------------------------------------------------------- dunnock through its C interface

def _ring(points):
    return struct.pack(f"<I{2 * len(points)}d", len(points), *(c for point in points for c in point))


def _text(value):
    data = value.encode("utf-8")
    return struct.pack("<I", len(data)) + data


def engine_input(parts, sheet, angles, *, straighten, search, preset, seed):
    """The version-6 input buffer (docs/input-format.md) as the 2.0.0 runs packed it: the sheet without a stock
    count, which dunnock.nest cannot express, a thickness of 2 mm and a density of 7.85 g/cm3 (they enter only the
    weights) and a 300 mm remnant length."""
    out = [struct.pack("<4sIddIddBddBBBQ", b"PNC1", 6, SPACING, EDGE, ROTATION_STEPS[angles], REMNANT_MM, 2.0, True,
                       7.85, 0.0, straighten, search, PRESETS[preset], seed),
           struct.pack("<I", 1), _text(sheet.id), struct.pack("<ddBq", sheet.length_mm, sheet.width_mm, False, 0),
           struct.pack("<I", len(parts))]
    epoch = date(1970, 1, 1)
    for p in parts:
        day = (p.planned_start - epoch).days if p.planned_start else 0
        out += [_text(p.id), struct.pack("<IBi", p.quantity, p.planned_start is not None, day), _ring(p.outline),
                struct.pack("<I", len(p.holes)), *(_ring(hole) for hole in p.holes)]
    return b"".join(out)


def library_path():
    """DUNNOCK_LIBRARY if set, else the library of the installed dunnock package."""
    return Path(os.environ.get("DUNNOCK_LIBRARY") or Path(dunnock.__file__).parent / "libdunnock.so")


def compute(data):
    """(result text, seconds) of one dunnock_compute call."""
    import ctypes

    library = ctypes.CDLL(str(library_path()))
    library.dunnock_abi_version.restype = ctypes.c_int32
    library.dunnock_compute.restype = ctypes.c_int32
    library.dunnock_compute.argtypes = (ctypes.c_char_p, ctypes.c_int64, ctypes.POINTER(ctypes.c_void_p))
    library.dunnock_free.restype = None
    library.dunnock_free.argtypes = (ctypes.c_void_p,)
    if library.dunnock_abi_version() != 6:
        raise RuntimeError(f"{library_path()} has ABI version {library.dunnock_abi_version()}, not 6")
    result = ctypes.c_void_p()
    started = time.perf_counter()
    status = library.dunnock_compute(data, len(data), ctypes.byref(result))
    seconds = time.perf_counter() - started
    if status:
        raise RuntimeError(f"dunnock status {status}")
    try:
        return ctypes.string_at(result.value), seconds
    finally:
        library.dunnock_free(result)


def calibration_seconds(preset, seed):
    """The calibration job: the first layout alone (no search) of the mixed job on 2500 x 1250 sheets."""
    data = engine_input(CALIBRATION, SHEET, (0, 90, 180, 270), straighten=True, search=False, preset=preset,
                        seed=seed)
    return compute(data)[1]


# ---------------------------------------------------------------- the programs: each returns (sheets, seconds)
# A sheet is a list of (part index, placed polygon).

def run_dunnock(parts, angles, preset, seed, extra):
    """The public instances are drawn at their own rotations, so straightening is off: every placement is then one
    of the instance's rotations."""
    data = engine_input(parts, SHEET, angles, straighten=False, search=True, preset=preset, seed=seed)
    text, seconds = compute(data)
    plan = next(p for p in json.loads(text) if p["strategy"] == "highest_utilisation")
    index = {p.id: i for i, p in enumerate(parts)}
    sheets, odd = [], 0
    for placed_sheet in plan["sheets"]:
        placed = []
        for p in placed_sheet["placements"]:
            i = index[p["part_id"]]
            odd += p["rotation_deg"] % 90 != 0
            shape = rotate(solid(parts[i]), p["rotation_deg"], origin=(0, 0))
            low_x, low_y = shape.bounds[:2]
            placed.append((i, translate(shape, p["x_mm"] - low_x, p["y_mm"] - low_y)))
        sheets.append(placed)
    info = dunnock.build_info()
    extra.update(odd_angles=odd, sha=hashlib.sha256(text).hexdigest(),
                 library_sha256=hashlib.sha256(library_path().read_bytes()).hexdigest(),
                 source=f"engine source_sha256 {info['source_sha256']}, version {info['version']} ({info['compiler']})")
    return sheets, seconds


def run_ironnest(parts, angles, budget, seed, _extra):
    """ironnest keeps its separation from the sheet border too, so the full sheet gives the 5 mm edge. It has no
    part holes (its holes are keep-outs on the sheet), so each part is its outline."""
    import ironnest

    total = sum(p.quantity for p in parts)
    container = ([(0.0, 0.0), (SHEET.length_mm, 0.0), (SHEET.length_mm, SHEET.width_mm), (0.0, SHEET.width_mm)], [])
    started = time.perf_counter()
    per_sheet, unplaced = ironnest.nest_multi(
        [list(p.outline) for p in parts], [p.quantity for p in parts], [container] * total, SPACING,
        [float(a) for a in angles], seed, budget)
    seconds = time.perf_counter() - started
    if unplaced:
        raise RuntimeError(f"{len(unplaced)} instances not placed")
    sheets = [[(i, translate(rotate(solid(parts[i]), r, origin=(0, 0)), x, y)) for i, x, y, r in s]
              for s in per_sheet if s]
    return sheets, seconds


def run_packingsolver(parts, angles, seconds_limit, _seed, _extra):
    """PackingSolver's irregular bin packing, with part holes and spacing to the sheet edge. Its objective is the
    fewest sheets, then the largest leftover, as the sheet-lengths measure counts. It has no seed. A solution bin
    with copies > 1 is that many identical sheets."""
    import packingsolver.irregular as psi

    builder = psi.InstanceBuilder()
    builder.set_objective(psi.Objective.BinPackingWithLeftovers)
    builder.set_item_item_minimum_spacing(SPACING)
    builder.add_bin_type(psi.build_shape([(0, 0), (SHEET.length_mm, 0), (SHEET.length_mm, SHEET.width_mm),
                                          (0, SHEET.width_mm)]),
                         item_bin_minimum_spacing=EDGE, copies=sum(p.quantity for p in parts))
    for p in parts:
        shape = psi.ShapeWithHoles(psi.build_shape(list(p.outline)), [psi.build_shape(list(h)) for h in p.holes])
        builder.add_item_type(shape, allowed_rotations=[(a, a, False) for a in angles], copies=p.quantity)
    parameters = psi.OptimizeParameters()
    parameters.time_limit = seconds_limit
    parameters.verbosity_level = 0
    started = time.perf_counter()
    solution = psi.optimize(builder.build(), parameters).solution
    seconds = time.perf_counter() - started
    sheets = []
    for b in range(solution.number_of_different_bins()):
        placed_bin = solution.bin(b)
        placed = [(item.item_type_id,
                   translate(rotate(solid(parts[item.item_type_id]), item.angle, origin=(0, 0)),
                             item.bl_corner.x, item.bl_corner.y))
                  for item in placed_bin.items]
        sheets += [placed] * placed_bin.copies
    return sheets, seconds


def run_sparrow(parts, angles, seconds_limit, seed, extra):
    """One strip as high as the sheet's width; Sparrow keeps the separation from the strip's edges too. The result
    is one sheet as long as the strip (extra["strip"])."""
    data = {
        "name": "case", "strip_height": SHEET.width_mm, "min_item_separation": SPACING,
        "items": [{"id": i, "demand": p.quantity,
                   "orientation": {"rotation": {"mode": "discrete", "angles": list(angles)}},
                   "shape": {"type": "simple_polygon", "data": [list(xy) for xy in p.outline]}}
                  for i, p in enumerate(parts)],
    }
    with tempfile.TemporaryDirectory() as folder:
        Path(folder, "case.json").write_text(json.dumps(data))
        started = time.perf_counter()
        subprocess.run([SPARROW, "-i", "case.json", "-t", str(seconds_limit), "-s", str(seed), "--workers", "1"],
                       cwd=folder, check=True, capture_output=True)
        seconds = time.perf_counter() - started
        solution = json.loads(Path(folder, "output", "final_case.json").read_text())["solution"]
    placed = []
    for item in solution["layout"]["placed_items"]:
        i, move = item["item_id"], item["transformation"]
        placed.append((i, translate(rotate(solid(parts[i]), move["rotation"], origin=(0, 0)), *move["translation"])))
    extra["strip"] = solution["strip_width"]
    return [placed], seconds


# Both browser programs draw from Math.random. The harness replaces it with mulberry32 (Tommy Ettinger's
# public-domain generator), seeded with the run's seed, so that a run repeats.
MULBERRY32 = """let a = SEED >>> 0;
    Math.random = () => { a = a + 0x6D2B79F5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a);
        t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296; };"""
SVGNEST_SEED = """(() => {
    %s
    Object.defineProperty(navigator, 'hardwareConcurrency', {get: () => 1});  // Parallel.js: one worker at a time
})()"""
SVGNEST_START = """([svg, config]) => {
    SvgNest.config(config);
    const root = SvgNest.parsesvg(svg);
    SvgNest.setbin(root.querySelector('#bin'));
    window.nestBest = null; window.nestLayouts = 0;
    return SvgNest.start(() => {}, (list, efficiency, placed, total) => {
        window.nestLayouts += 1;
        if (list) window.nestBest = {layouts: window.nestLayouts, placed: placed, total: total,
            sheets: list.map(s => Array.from(s.querySelectorAll('g'))
                .map(g => [g.firstElementChild.getAttribute('id'), g.getAttribute('transform')]))};
    }) !== false;
}"""
SVGNEST_STOP = "() => { if (window.nestBest) SvgNest.stop(); return [window.nestBest, window.nestLayouts]; }"
# SVGnest and Deepnest move outlines and round the spacing's corners, each by up to their curve tolerance (default
# 0.3 mm). At 0.05 mm, with the spacing 5 mm plus four tolerances, every layout keeps 5 mm.
CURVE_TOLERANCE = 0.05


def descendants_cpu_seconds():
    """CPU seconds so far of every process below this one (a browser's processes are not this one's children, so
    getrusage does not count them)."""
    parent, ticks = {}, {}
    for stat in Path("/proc").glob("[0-9]*/stat"):
        try:
            fields = stat.read_text().rsplit(")", 1)[1].split()
        except OSError:
            continue
        parent[int(stat.parent.name)] = int(fields[1])
        ticks[int(stat.parent.name)] = int(fields[11]) + int(fields[12])
    total = 0
    for pid in parent:
        above = parent[pid]
        while above in parent and above != os.getpid():
            above = parent[above]
        if above == os.getpid():
            total += ticks[pid]
    return total / os.sysconf("SC_CLK_TCK")


def browser_rotations(angles):
    """SVGnest and Deepnest turn by 360°/n: the instance's set, for 1, 2 and 4 rotations."""
    if tuple(angles) != tuple(360 * n // len(angles) for n in range(len(angles))):
        raise RuntimeError(f"no rotation setting for {angles}")
    return len(angles)


def run_svgnest(parts, angles, seconds_limit, seed, extra):
    """SVGnest (the nesting core of Deepnest: no-fit polygons and a genetic algorithm over the order and the
    rotations) in headless Chromium, through its own SvgNest object. It searches until stopped: the run takes its
    best layout at the time limit, or its first layout when that comes later (seconds says so).

    It keeps half the spacing to the bin, so the bin is smaller by what makes the edge distance 5 mm. Population 10
    and mutation rate 10 are its defaults; part-in-part (useHoles) is on, concave exploring off (its default). Every
    copy of a part is its own polygon, drawn apart from the others."""
    import functools
    import http.server
    import threading

    from playwright.sync_api import sync_playwright

    spacing = SPACING + 4 * CURVE_TOLERANCE
    inset = EDGE - spacing / 2
    elements = [f'<rect id="bin" x="0" y="0" width="{SHEET.length_mm - 2 * inset!r}" '
                f'height="{SHEET.width_mm - 2 * inset!r}"/>']
    drawn, x, y, row = {}, 0.0, SHEET.width_mm + 100.0, 0.0
    for i, p in enumerate(parts):
        points = outline(p)
        low_x, low_y = min(px for px, _ in points), min(py for _, py in points)
        width, height = max(px for px, _ in points) - low_x, max(py for _, py in points) - low_y
        for k in range(p.quantity):
            if x and x + width > 6000:
                x, y, row = 0.0, y + row + 50.0, 0.0
            rings = [[(px - low_x + x, py - low_y + y) for px, py in ring] for ring in (points, *p.holes)]
            drawn[f"p{i}_{k}"] = (i, Polygon(rings[0], rings[1:]))
            for n, ring in enumerate(rings):
                name = f"p{i}_{k}" if n == 0 else f"p{i}_{k}_h{n}"
                elements.append(f'<polygon id="{name}" points="{" ".join(f"{px!r},{py!r}" for px, py in ring)}"/>')
            x, row = x + width + 50.0, max(row, height)
    svg = '<svg xmlns="http://www.w3.org/2000/svg">' + "".join(elements) + "</svg>"
    config = {"spacing": spacing, "curveTolerance": CURVE_TOLERANCE, "rotations": browser_rotations(angles),
              "populationSize": 10, "mutationRate": 10, "useHoles": True, "exploreConcave": False}

    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *_):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Quiet, directory=SVGNEST))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        with sync_playwright() as play:
            browser = play.chromium.launch()
            page = browser.new_page()
            page.add_init_script(SVGNEST_SEED % MULBERRY32.replace("SEED", str(seed)))
            page.goto(f"http://127.0.0.1:{server.server_address[1]}/index.html")
            started = time.perf_counter()
            if not page.evaluate(SVGNEST_START, [svg, config]):
                raise RuntimeError("SvgNest.start refused the input")
            page.wait_for_timeout(seconds_limit * 1000)
            best, layouts = page.evaluate(SVGNEST_STOP)
            while not best:  # no layout yet: its first one, however late (the run's own limit ends a hung one)
                page.wait_for_timeout(500)
                best, layouts = page.evaluate(SVGNEST_STOP)
            seconds = time.perf_counter() - started
            extra["cpu_seconds"] = descendants_cpu_seconds()  # Chromium's processes, before they end
            browser.close()
    finally:
        server.shutdown()
    extra["layouts"] = layouts
    if best["placed"] != best["total"]:
        raise RuntimeError(f"{best['total'] - best['placed']} instances not placed")
    sheets = []
    for placed_sheet in best["sheets"]:
        placed = []
        for name, transform in placed_sheet:
            move_x, move_y, angle = map(float, re.fullmatch(r"translate\((\S+) (\S+)\) rotate\((\S+)\)",
                                                            transform).groups())
            i, shape = drawn[name]
            placed.append((i, translate(rotate(shape, angle, origin=(0, 0)), move_x + EDGE, move_y + EDGE)))
        sheets.append(placed)
    return sheets, seconds


def run_deepnest(parts, angles, seconds_limit, seed, extra):
    """Deepnest itself (deepnest-next: Electron, its native no-fit polygons, the genetic algorithm over the order
    and the rotations), started under Xvfb by drivers/deepnest.js and fed through its own DeepNest object. It
    searches until stopped: the run takes its best layout at the time limit, or its first layout when that comes
    later (seconds says so).

    Settings for material: placement "gravity" (its strip-like placement), line merging off (that trades material
    for cutting time), simplify off, population 10 and mutation rate 10 (its defaults), one thread. It keeps half
    the spacing to the sheet, so the sheet is smaller by what makes the edge distance 5 mm."""
    spacing = SPACING + 4 * CURVE_TOLERANCE
    inset = EDGE - spacing / 2
    job = {"sheet": [SHEET.length_mm - 2 * inset, SHEET.width_mm - 2 * inset], "seconds": seconds_limit,
           "seed": seed, "firstLayoutSeconds": RUN_LIMIT_SECONDS - 300,
           "parts": [{"points": outline(p), "holes": [list(h) for h in p.holes], "count": p.quantity} for p in parts],
           "config": {"spacing": spacing, "curveTolerance": CURVE_TOLERANCE, "rotations": browser_rotations(angles),
                      "populationSize": 10, "mutationRate": 10, "threads": 1, "placementType": "gravity",
                      "mergeLines": False, "simplify": False, "timeRatio": 0}}
    # xvfb-run sends the driver's stderr to stdout: the result is the last JSON line, its log the lines before.
    command = ["xvfb-run", "-a", "node", str(HERE / "drivers" / "deepnest.js"), DEEPNEST]
    # The prebuilt no-fit polygon module needs GCC 13's C++ runtime, which the image keeps apart for Deepnest.
    env = dict(os.environ, LD_LIBRARY_PATH=DEEPNEST_LIB)
    with tempfile.TemporaryFile("w+") as log:
        done = subprocess.run(command, input=json.dumps(job), stdout=log, stderr=subprocess.STDOUT, text=True, env=env)
        log.seek(0)
        lines = log.read().splitlines()
    found = [line for line in lines if line.startswith('{"')]
    result = json.loads(found[-1]) if found else {"error": f"the driver ended with exit code {done.returncode}"}
    if "error" in result:
        raise RuntimeError(result["error"] + " | " + " / ".join(x for x in lines[-5:] if not x.startswith('{"'))[-200:])
    extra["layouts"] = result["layouts"]
    sheets = [[(p["part"], translate(rotate(solid(parts[p["part"]]), p["rotation"], origin=(0, 0)),
                                     p["x"] + inset, p["y"] + inset)) for p in placed] for placed in result["sheets"]]
    return [s for s in sheets if s], result["seconds"]


def run_libnest2d(parts, angles, config, _seed, _extra):
    """libnest2d (the arranger of PrusaSlicer and Cura) through drivers/libnest2d.cpp, once: it builds one layout
    and has neither a time limit nor a seed. `config` names the selection and the placer (LIBNEST2D_CONFIGS);
    accuracy is 1.0 (its best) and it runs on one thread.

    Its no-fit polygons are for convex shapes only (the library's own limit), so the NFP placer gets each part's
    convex hull, as PrusaSlicer and Cura give it; the bottom-left placer gets the outline. It keeps half the
    distance to the bin, so the bin is the sheet less 2.5 mm on each side. It has no part holes."""
    unit = 10000.0  # coordinate units per mm (its coordinates are integers)
    inset = EDGE - SPACING / 2
    lines = [f"{config} {(SHEET.length_mm - 2 * inset) * unit!r} {(SHEET.width_mm - 2 * inset) * unit!r} "
             f"{SPACING * unit!r} 1.0", f"{len(angles)} {' '.join(str(a) for a in angles)}",
             str(sum(p.quantity for p in parts))]
    order = []
    for i, p in enumerate(parts):
        ring = Polygon(outline(p))
        ring = ring.convex_hull if config.startswith("nfp") else ring
        points = list(ring.exterior.coords)[:-1]
        if ring.exterior.is_ccw:
            points.reverse()  # libnest2d's polygons are clockwise
        line = f"{len(points)} " + " ".join(f"{x * unit!r} {y * unit!r}" for x, y in points)
        lines += [line] * p.quantity
        order += [i] * p.quantity
    started = time.perf_counter()
    done = subprocess.run([LIBNEST2D], input="\n".join(lines) + "\n", capture_output=True, text=True, check=True)
    seconds = time.perf_counter() - started
    sheets = {}
    placed_lines = [line for line in done.stdout.splitlines() if line.startswith("item ")]  # the library prints too
    for i, line in zip(order, placed_lines, strict=True):
        _, bin_id, x, y, angle = line.split()
        if int(bin_id) < 0:
            raise RuntimeError("an instance was not placed")
        shape = translate(rotate(solid(parts[i]), float(angle), origin=(0, 0)), float(x) / unit + inset,
                          float(y) / unit + inset)
        sheets.setdefault(int(bin_id), []).append((i, shape))
    return [sheets[b] for b in sorted(sheets)], seconds


RUNNERS = {"dunnock": run_dunnock, "ironnest": run_ironnest, "packingsolver": run_packingsolver,
           "sparrow": run_sparrow, "deepnest": run_deepnest, "svgnest": run_svgnest, "libnest2d": run_libnest2d}


# ---------------------------------------------------------------- the checker

def check(parts, sheets, length):
    """The first fault in a layout on sheets `length` mm long, or None."""
    placed = [0] * len(parts)
    for s in sheets:
        shapes = [shape for _, shape in s]
        for i, shape in s:
            placed[i] += 1
            x0, y0, x1, y1 = shape.bounds
            if x0 < EDGE - TOLERANCE or y0 < EDGE - TOLERANCE or x1 > length - EDGE + TOLERANCE or \
                    y1 > SHEET.width_mm - EDGE + TOLERANCE:
                return f"part {parts[i].id} closer than {EDGE} mm to the sheet edge"
        tree = STRtree(shapes)
        for a, b in zip(*tree.query(shapes, predicate="dwithin", distance=SPACING - TOLERANCE)):
            if a < b:
                return f"parts {a} and {b} on one sheet are {shapes[a].distance(shapes[b]):.3f} mm apart"
    for p, n in zip(parts, placed):
        if n != p.quantity:
            return f"part {p.id} placed {n} times of {p.quantity}"
    return None


# ---------------------------------------------------------------- runs and groups

def one_run(case, tool, param, seed):
    """One run's row. dunnock's param is its preset (run_group moves it to the row's "preset")."""
    parts, angles = instance(case)
    row = {"case": case, "tool": tool, "param": None if tool == "dunnock" else param, "seed": seed}
    extra = {}
    try:
        sheets, seconds = RUNNERS[tool](parts, angles, param, seed, extra)
        if not sheets:
            raise RuntimeError("the program returned no layout")
        strip = extra.pop("strip", None)
        row["fault"] = check(parts, sheets, strip or SHEET.length_mm)
        if strip:
            row["sheets"] = row["sheet_lengths"] = strip / SHEET.length_mm
            used_area = strip * SHEET.width_mm
        else:
            row["sheets"] = len(sheets)
            # The emptiest sheet is cut last, and what lies right of its parts and edge distance is remnant.
            last = min(max(shape.bounds[2] for _, shape in s) for s in sheets) + EDGE
            row["sheet_lengths"] = len(sheets) - 1 + last / SHEET.length_mm
            used_area = len(sheets) * SHEET.length_mm * SHEET.width_mm
        if tool == "dunnock":
            row["rss_mb"] = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024  # this process, shapely too
        row["seconds"] = seconds
        own, children = resource.getrusage(resource.RUSAGE_SELF), resource.getrusage(resource.RUSAGE_CHILDREN)
        # More CPU than wall time means the program used more than one thread.
        row["cpu_seconds"] = own.ru_utime + own.ru_stime + children.ru_utime + children.ru_stime
        row["utilisation"] = sum(shape.area for s in sheets for _, shape in s) / used_area
        row.update(extra)
    except Exception as error:  # one failed run is a row, not the end of the benchmark
        row["error"] = f"{type(error).__name__}: {error}"[:300]
    return row


def bounded(command, head):
    """The JSON that `command` prints, run in its own process group and killed after RUN_LIMIT_SECONDS."""
    process = subprocess.Popen([sys.executable, __file__, *command], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               start_new_session=True, text=True)
    try:
        out, err = process.communicate(timeout=RUN_LIMIT_SECONDS)
        return json.loads(out)
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)  # with its children: Sparrow, the browsers
        process.wait()
        return {**head, "error": f"no result within {RUN_LIMIT_SECONDS} s"}
    except json.JSONDecodeError:
        return {**head, "error": f"the run ended with exit code {process.returncode} and no result: {err[-300:]}"}


def cpu_model():
    """/proc/cpuinfo's model name, or the vendor, family and model numbers where it says "unknown"."""
    try:
        first = Path("/proc/cpuinfo").read_text().split("\n\n")[0]
    except OSError:
        return "unknown"
    fields = dict((k.strip(), v.strip()) for k, _, v in (line.partition(":") for line in first.splitlines()))
    if fields.get("model name", "unknown") != "unknown":
        return fields["model name"]
    return f"{fields.get('vendor_id', '?')} family {fields.get('cpu family', '?')} model {fields.get('model', '?')}"


def group_name(group):
    return hashlib.sha256(json.dumps(group).encode()).hexdigest()[:16]


def run_group(group):
    """The group's runs one after the other, between two calibration jobs with the group's preset and seed
    (dunnock's group) or fast and seed 0."""
    preset, seed = (group[0][2], group[0][3]) if group[0][1] == "dunnock" else ("fast", 0)
    before = bounded(["calibrate", preset, str(seed)], {})
    rows = [bounded(["one", json.dumps(job)], dict(zip(("case", "tool", "param", "seed"), job))) for job in group]
    after = bounded(["calibrate", preset, str(seed)], {})
    for row in rows:
        if row["tool"] == "dunnock":
            row.update(param=None, preset=preset)
        row.update(group=group_name(group), calibration_seconds=before.get("seconds"),
                   calibration_after_seconds=after.get("seconds"), cpu_model=cpu_model())
    return rows


def groups(tools, cases, levels, seeds):
    """The groups that the 2.0.0 runs had. Per instance and level: dunnock alone per seed; ironnest and Sparrow per
    seed, with PackingSolver (no seed) in the first seed's group; Deepnest and SVGnest alone per seed. libnest2d
    (no time limit, no seed): its four settings in one group per instance."""
    for case in cases:
        if "libnest2d" in tools:
            yield [[case, "libnest2d", config, 0] for config in LIBNEST2D_CONFIGS]
        for level in levels:
            preset, budget = LEVELS[level]
            if "dunnock" in tools:
                yield from ([[case, "dunnock", preset, seed]] for seed in seeds or SEEDS["dunnock"])
            for n, seed in enumerate(seeds or SEEDS["others"]):
                group = [job for job in ([case, "ironnest", budget, seed], [case, "sparrow", level, seed])
                         if job[1] in tools]
                if n == 0 and "packingsolver" in tools:
                    group.append([case, "packingsolver", level, 0])
                if group:
                    yield group
                yield from ([[case, tool, level, seed]] for tool in ("deepnest", "svgnest") if tool in tools)


def run(out, todo, jobs):
    done = set()
    if out.exists():
        done = {json.loads(line)["group"] for line in out.read_text().splitlines()}
    todo = [group for group in todo if group_name(group) not in done]
    print(f"{len(todo)} groups to run ({len(done)} already in {out})", flush=True)
    with ThreadPoolExecutor(jobs) as pool, out.open("a") as sink:
        futures = [pool.submit(run_group, group) for group in todo]
        for n, future in enumerate(as_completed(futures), 1):
            rows = future.result()
            sink.write("".join(json.dumps(row) + "\n" for row in rows))
            sink.flush()
            for row in rows:
                outcome = row.get("error") or row.get("fault") or f"{row['sheet_lengths']:.4f} sheet lengths"
                print(f"[{n}/{len(todo)}] {row['case']:9} {row['tool']:13} {row.get('preset') or row['param']} "
                      f"seed {row['seed']}: {outcome}", flush=True)


def names(text, known):
    chosen = text.split(",")
    unknown = [x for x in chosen if x not in known]
    if unknown:
        raise SystemExit(f"unknown: {', '.join(unknown)} (known: {', '.join(map(str, known))})")
    return chosen


def main():
    if sys.argv[1:2] == ["one"]:
        print(json.dumps(one_run(*json.loads(sys.argv[2]))))
        return
    if sys.argv[1:2] == ["calibrate"]:
        print(json.dumps({"seconds": calibration_seconds(sys.argv[2], int(sys.argv[3]))}))
        return
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("command", choices=["run"])
    parser.add_argument("out", type=Path)
    parser.add_argument("--tools", default=",".join(TOOLS))
    parser.add_argument("--cases", default=",".join(PUBLIC + HELD_OUT), help="instance names, or public, held-out")
    parser.add_argument("--levels", default="10,60,600")
    parser.add_argument("--seeds")
    parser.add_argument("--jobs", type=int, default=1, help="groups at a time; give each one core")
    a = parser.parse_args()
    cases = a.cases.replace("held-out", ",".join(HELD_OUT)).replace("public", ",".join(PUBLIC))
    todo = list(groups(names(a.tools, TOOLS), names(cases, PUBLIC + HELD_OUT),
                       [int(x) for x in names(a.levels, [str(level) for level in LEVELS])],
                       a.seeds and [int(x) for x in a.seeds.split(",")]))
    run(a.out, todo, a.jobs)


if __name__ == "__main__":
    main()
