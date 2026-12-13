"""Scores dunnock's runs against the other programs' runs.

    python benchmarks/score.py FOLDER [FOLDER ...] [--out DIR]
    python benchmarks/score.py --check benchmarks/results/2.0.0

Every *.jsonl file under each FOLDER is read. A row whose tool is "dunnock" is one of dunnock's runs; any other row
is a run of one of the six other programs. Writes score.md and score.json to --out (default: the first FOLDER), and
compare_rc.md when there are rows of the build "rc" (the 2.0.0 release candidate, run in the same container as the
shipped build). --check reads the folder's manifest.json, checks the sha256 of every file it lists, and checks that
this script writes the committed score.md, score.json and compare_rc.md again byte for byte.

The rules:
- A run counts when it has no fault and no error. A Deepnest or SVGnest run over 1.1 times its time limit is
  dropped (its first layout came after the limit). libnest2d has no time limit and counts at every level.
- Levels: fast is scored at 10 s (ironnest at 250 samples), balanced at 60 s (1000), thorough at 600 s (4000).
- Win: dunnock's sheet lengths strictly shorter than the best run of every other program at the level. Sparrow
  packs one strip, so it counts only where dunnock's layout is one sheet.
- Robust: won on more than half of the seeds (3 of 5).
- Gap: dunnock's sheet lengths over the other program's, minus 1 (negative: dunnock's is shorter). Per case the
  gap is the mean over the seeds.
- Seconds are reported as measured, and normalized: seconds / mean(calibration before, calibration after) x 1.40.

Standard library only, so the check runs anywhere.
"""
import argparse
import hashlib
import json
import statistics as st
import sys
from pathlib import Path

PUBLIC = ("albano", "blaz1", "dagli", "fu", "jakobs1", "jakobs2", "mao", "marques", "shapes0", "shapes1", "shirts",
          "swim", "trousers", *[f"gardeyn{i}" for i in range(10)])
# ESICUP strip-packing instances outside PUBLIC; no version of dunnock was tuned on them.
HELD_OUT = ("dighe1", "dighe2", "han", "poly1a", "poly2a", "poly2b", "poly3a", "poly3b", "poly4a", "poly4b", "poly5a",
            "poly5b")
# Per level in seconds: dunnock's preset, and ironnest's sample budget (ironnest has no time limit).
LEVELS = {10: ("fast", 250), 60: ("balanced", 1000), 600: ("thorough", 4000)}
PRESETS = {preset: level for level, (preset, _) in LEVELS.items()}
LEVEL_OF = {param: level for level, (_, budget) in LEVELS.items() for param in (level, budget)}  # a run's param
TOOLS = ("packingsolver", "sparrow", "ironnest", "deepnest", "svgnest", "libnest2d")
LATE = 1.1
NORMALIZE = 1.40
OUTPUTS = ("score.md", "score.json", "compare_rc.md")


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def read(folders):
    """dunnock's rows (release and rc), the other programs' rows, and the sha256 of every file that gave a row to
    the score, by path relative to its folder."""
    ours, rc, rivals, inputs = {}, {}, [], {}
    for folder in folders:
        for path in sorted(folder.rglob("*.jsonl")):
            scored = False
            for line in path.read_text(encoding="utf-8").splitlines():
                r = json.loads(line)
                if r["tool"] == "dunnock":
                    rows = rc if r.get("build") == "rc" else ours
                    key = (r["preset"], r["seed"], r["case"])
                    if key in rows:
                        raise SystemExit(f"{path}: a second row for {key}")
                    rows[key] = r
                    scored = scored or rows is ours
                elif r["tool"] in TOOLS:
                    rivals.append(r)
                    scored = True
                else:
                    raise SystemExit(f"{path}: unknown tool {r['tool']!r}")
            if scored:
                name = path.relative_to(folder).as_posix()
                inputs[name if len(folders) == 1 else f"{folder.name}/{name}"] = sha256(path.read_bytes())
    return ours, rc, rivals, inputs


def rival_runs(rows):
    """(tool, level, case) -> the sheet lengths of every counted run."""
    runs = {}
    for r in rows:
        if "error" in r or r.get("fault") or "sheet_lengths" not in r:
            continue
        if r["tool"] in ("deepnest", "svgnest") and r.get("seconds", 0) > LATE * r["param"]:
            continue
        for level in (tuple(LEVELS) if r["tool"] == "libnest2d" else (LEVEL_OF[r["param"]],)):
            runs.setdefault((r["tool"], level, r["case"]), []).append(r["sheet_lengths"])
    return runs


def counted(r):
    return r is not None and "sheet_lengths" in r and not r.get("fault") and "error" not in r


def normalized(r):
    return r["seconds"] / ((r["calibration_seconds"] + r["calibration_after_seconds"]) / 2) * NORMALIZE


def stats(values):
    if not values:
        return None
    return {"n": len(values), "median": st.median(values), "mean": st.mean(values), "min": min(values),
            "max": max(values)}


def score(preset, held, ours, runs):
    """`ours`: seed -> {case: row} of one preset on one set."""
    lv, cases = PRESETS[preset], (HELD_OUT if held else PUBLIC)
    seeds = sorted(ours)
    need = len(seeds) // 2 + 1
    per_case, per_rival = {}, {t: {"best": [], "median": [], "wins_best": 0, "wins_median": 0, "n": 0} for t in TOOLS}
    problems = []
    for c in cases:
        rows = {s: ours[s].get(c) for s in seeds}
        bad = {s: (r or {}).get("fault") or (r or {}).get("error") or "missing" for s, r in rows.items()
               if not counted(r)}
        if bad:
            problems.append({"case": c, "seeds": bad})
        good = {s: r for s, r in rows.items() if counted(r)}
        if not good:
            continue
        one_sheet = all(r["sheets"] == 1 for r in good.values())
        gaps = {}
        for s, r in good.items():
            tools = [t for t in TOOLS if (r["sheets"] == 1 or t != "sparrow") and (t, lv, c) in runs]
            best = min(min(runs[(t, lv, c)]) for t in tools)
            gaps[s] = r["sheet_lengths"] / best - 1
        won = sum(g < 0 for g in gaps.values())
        per_case[c] = {"sheets": {s: r["sheets"] for s, r in good.items()},
                       "sheet_lengths": {s: r["sheet_lengths"] for s, r in good.items()},
                       "gap_to_best_rival": gaps, "mean_gap": st.mean(gaps.values()), "seeds_won": won,
                       "robust": won >= need, "one_sheet": one_sheet}
        for t in TOOLS:
            if t == "sparrow" and not one_sheet or (t, lv, c) not in runs:
                continue
            rr = runs[(t, lv, c)]
            pr = per_rival[t]
            pr["n"] += 1
            gb = [r["sheet_lengths"] / min(rr) - 1 for r in good.values()]
            gm = [r["sheet_lengths"] / st.median(rr) - 1 for r in good.values()]
            pr["best"].append(st.mean(gb))
            pr["median"].append(st.mean(gm))
            pr["wins_best"] += sum(g < 0 for g in gb) >= need
            pr["wins_median"] += sum(g < 0 for g in gm) >= need
    rows = [r for s in seeds for r in ours[s].values() if r.get("case") in cases]
    timed = [r for r in rows if "seconds" in r and "calibration_seconds" in r]
    raw = [r["seconds"] for r in timed]
    norm = [normalized(r) for r in timed]
    gaps_all = [v["mean_gap"] for v in per_case.values()]
    return {
        "preset": preset, "level_s": lv, "set": "held-out" if held else "public", "seeds": seeds,
        "robust_rule": f">= {need} of {len(seeds)} seeds", "cases": len(cases), "cases_scored": len(per_case),
        "wins_per_seed": {s: sum(per_case[c]["gap_to_best_rival"].get(s, 1) < 0 for c in per_case) for s in seeds},
        "robust_wins": sum(v["robust"] for v in per_case.values()),
        "won_every_seed": sum(v["seeds_won"] == len(seeds) for v in per_case.values()),
        "gap_to_best_rival": stats(gaps_all),
        "gap_one_sheet": stats([v["mean_gap"] for v in per_case.values() if v["one_sheet"]]),
        "gap_more_sheets": stats([v["mean_gap"] for v in per_case.values() if not v["one_sheet"]]),
        "not_robust": {c: round(v["mean_gap"] * 100, 3) for c, v in per_case.items() if not v["robust"]},
        "per_rival": {t: {"cases": v["n"], "robust_wins_vs_best_run": v["wins_best"],
                          "robust_wins_vs_median_run": v["wins_median"],
                          "gap_vs_best_run": stats(v["best"]), "gap_vs_median_run": stats(v["median"])}
                      for t, v in per_rival.items()},
        "seconds_raw": stats(raw), "seconds_normalized": stats(norm),
        "runs_over_level_raw": sum(x > lv for x in raw), "runs_over_level_normalized": sum(x > lv for x in norm),
        "runs_timed": len(raw),
        "cpu_seconds": stats([r["cpu_seconds"] for r in timed if "cpu_seconds" in r]),
        "rss_mb": stats([r["rss_mb"] for r in timed if "rss_mb" in r]),
        "problems": problems,
        "per_case": per_case,
    }


def pct(x):
    return "n/a" if x is None else f"{x * 100:+.2f} %"


def secs(s):
    return "n/a" if s is None else f"median {s['median']:.2f} s, max {s['max']:.2f} s, min {s['min']:.2f} s"


def markdown(results, inputs):
    out = ["# dunnock against the six rivals", "",
           "Written by `benchmarks/score.py`. Rules: see the script's docstring. Inputs and their sha256 at the end.",
           ""]
    out += ["## Summary", "",
            "| Preset (level) | Set | Wins per seed | Robust wins | Won on every seed | Gap to best rival, median (mean) | Seconds raw | Seconds normalized | Runs over the level (raw / normalized) |",
            "| --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for r in results:
        g = r["gap_to_best_rival"]
        out.append(f"| {r['preset']} ({r['level_s']} s) | {r['set']} | "
                   f"{'/'.join(str(r['wins_per_seed'][s]) for s in r['seeds'])} | {r['robust_wins']} of {r['cases']} | "
                   f"{r['won_every_seed']} | {pct(g and g['median'])} ({pct(g and g['mean'])}) | "
                   f"{secs(r['seconds_raw'])} | {secs(r['seconds_normalized'])} | "
                   f"{r['runs_over_level_raw']} / {r['runs_over_level_normalized']} of {r['runs_timed']} |")
    out += ["", "## Per rival", "",
            "Robust wins against the rival's best run and its median run; gap = median over the cases of the mean gap "
            "over the seeds.", "",
            "| Preset | Set | Rival | Cases | Robust wins vs best run | Gap vs best run, median (mean) | Robust wins vs median run | Gap vs median run, median |",
            "| --- | --- | --- | --- | --- | --- | --- | --- |"]
    for r in results:
        for t, v in r["per_rival"].items():
            if not v["cases"]:
                continue
            gb, gm = v["gap_vs_best_run"], v["gap_vs_median_run"]
            out.append(f"| {r['preset']} | {r['set']} | {t} | {v['cases']} | {v['robust_wins_vs_best_run']} | "
                       f"{pct(gb['median'])} ({pct(gb['mean'])}) | {v['robust_wins_vs_median_run']} | {pct(gm['median'])} |")
    out += ["", "## One sheet and more sheets", "",
            "| Preset | Set | One-sheet cases: gap median (mean), n | More-sheet cases: gap median (mean), n |",
            "| --- | --- | --- | --- |"]
    for r in results:
        a, b = r["gap_one_sheet"], r["gap_more_sheets"]
        fa = "n/a" if a is None else f"{pct(a['median'])} ({pct(a['mean'])}), {a['n']}"
        fb = "n/a" if b is None else f"{pct(b['median'])} ({pct(b['mean'])}), {b['n']}"
        out.append(f"| {r['preset']} | {r['set']} | {fa} | {fb} |")
    out += ["", "## Not won robustly (mean gap to the best rival, %)", ""]
    for r in results:
        out.append(f"- {r['preset']}, {r['set']}: " + (", ".join(f"{c} {g:+.3f}" for c, g in r["not_robust"].items())
                                                       or "none"))
    out += ["", "## Faults, errors and missing rows", ""]
    for r in results:
        out.append(f"- {r['preset']}, {r['set']}: " + (json.dumps(r["problems"]) if r["problems"] else "none"))
    out += ["", "## Other measures", "", "| Preset | Set | CPU seconds | Peak RSS MB |", "| --- | --- | --- | --- |"]
    for r in results:
        c, m = r["cpu_seconds"], r["rss_mb"]
        rss = "n/a" if m is None else f"median {m['median']:.1f}, max {m['max']:.1f}"
        out.append(f"| {r['preset']} | {r['set']} | {secs(c)} | {rss} |")
    out += ["", "## Inputs", "", "| File | sha256 |", "| --- | --- |"]
    out += [f"| `{k}` | `{v}` |" for k, v in sorted(inputs.items())]
    return "\n".join(out) + "\n"


def compare_rc(ours, rc):
    """The release candidate against the shipped build, pair by pair: same bytes, and the change of the sheet
    lengths (shipped over rc, minus 1)."""
    out = ["# The shipped 2.0.0 build against the release candidate (rc), pair by pair", "",
           "Written by `benchmarks/score.py`. Change = shipped sheet lengths / rc sheet lengths - 1, per pair; one "
           "container per pair.", "",
           "| Preset | Pairs | Same bytes | Shipped shorter | Shipped longer | Same length, other bytes | Sheets changed | "
           "Change: median | mean | min | max |", "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for preset in PRESETS:
        keys = sorted(k for k in rc if k[0] == preset)
        same = shorter = longer = flat = sheets = 0
        changes = []
        for key in keys:
            a, b = rc[key], ours[key]
            if a.get("sha") == b.get("sha"):
                same += 1
            change = b["sheet_lengths"] / a["sheet_lengths"] - 1
            changes.append(change)
            if a.get("sha") != b.get("sha"):
                shorter += change < 0
                longer += change > 0
                flat += change == 0
            sheets += a["sheets"] != b["sheets"]
        out.append(f"| {preset} | {len(keys)} | {same} | {shorter} | {longer} | {flat} | {sheets} | "
                   f"{change_pct(st.median(changes))} | {change_pct(st.mean(changes))} | {change_pct(min(changes))} | "
                   f"{change_pct(max(changes))} |")
    return "\n".join(out) + "\n"


def change_pct(x):
    return f"{x * 100:+.3f} %"


def outputs(folders):
    """File name -> the text this script writes for the rows in `folders`."""
    ours, rc, rivals, inputs = read(folders)
    runs = rival_runs(rivals)
    results = []
    for held in (False, True):
        for preset in PRESETS:
            by_seed = {}
            for (p, seed, case), r in ours.items():
                if p == preset and case in (HELD_OUT if held else PUBLIC):
                    by_seed.setdefault(seed, {})[case] = r
            if by_seed:
                results.append(score(preset, held, by_seed, runs))
    texts = {"score.md": markdown(results, inputs),
             "score.json": json.dumps({"results": results, "inputs": dict(sorted(inputs.items()))}, indent=1) + "\n"}
    if rc:
        texts["compare_rc.md"] = compare_rc(ours, rc)
    return texts


def check(folder):
    """Problems with the evidence in `folder`: files that differ from the manifest, files it does not list, and
    outputs that this script would write differently."""
    manifest = json.loads((folder / "manifest.json").read_text(encoding="utf-8"))["files"]
    listed = {entry["file"] for entry in manifest} | {"manifest.json"}
    problems = [f"{entry['file']}: sha256 differs from the manifest" for entry in manifest
                if sha256((folder / entry["file"]).read_bytes()) != entry["sha256"]]
    problems += [f"{path.relative_to(folder).as_posix()}: not in the manifest" for path in sorted(folder.rglob("*"))
                 if path.is_file() and path.relative_to(folder).as_posix() not in listed]
    for name, text in outputs([folder]).items():
        if (folder / name).read_bytes() != text.encode("utf-8"):
            problems.append(f"{name}: score.py writes other bytes")
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("folders", type=Path, nargs="+")
    ap.add_argument("--out", type=Path)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    if a.check:
        problems = [problem for folder in a.folders for problem in check(folder)]
        print("\n".join(problems) if problems else "evidence and scores as committed")
        sys.exit(1 if problems else 0)
    out_dir = a.out or a.folders[0]
    out_dir.mkdir(parents=True, exist_ok=True)
    for name, text in outputs(a.folders).items():
        (out_dir / name).write_text(text, encoding="utf-8", newline="\n")
    print((out_dir / "score.md").read_text(encoding="utf-8"))


if __name__ == "__main__":
    main()
