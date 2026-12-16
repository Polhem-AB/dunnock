"""Computes every number of the paper from the rows in the dunnock repository and the ablation rows.

    python3 facts.py CHECKOUT

CHECKOUT is a checkout of github.com/Polhem-AB/dunnock. Reads its benchmarks/results/2.0.0 (after checking it with
the repository's own `score.py --check` rules), CHECKOUT's instance list, work/instances and ablation/rows/*.jsonl.
Writes facts.json (read by figures.py), numbers.tex (macros used in the text) and tables/*.tex. Standard library only.
"""
import json
import statistics as st
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
CHECKOUT = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(CHECKOUT / "benchmarks"))
import score as S  # noqa: E402

EVIDENCE = CHECKOUT / "benchmarks" / "results" / "2.0.0"
PRESETS = ("fast", "balanced", "thorough")
NAMES = {"packingsolver": "PackingSolver", "sparrow": "Sparrow", "ironnest": "ironnest", "deepnest": "Deepnest",
         "svgnest": "SVGnest", "libnest2d": "libnest2d"}
SHORT = {"packingsolver": "PS", "sparrow": "Sp", "ironnest": "ir", "deepnest": "De", "svgnest": "SV", "libnest2d": "li"}
ALL_TOOLS = S.TOOLS
VARIANTS = (("release", "Release"), ("no-beam", "No beam fill"), ("no-squeeze", "No main squeeze"),
            ("no-compaction", "No compaction"), ("coarse-outlines", "Coarse outlines only"),
            ("first-layout", "Search off"))

problems = S.check(EVIDENCE)
if problems:
    raise SystemExit("the evidence does not check:\n" + "\n".join(problems))
ours, _rc, rival_rows, _inputs = S.read([EVIDENCE])
RUNS = S.rival_runs(rival_rows)


def by_seed(rows, preset, held):
    out = {}
    for (p, seed, case), r in rows.items():
        if p == preset and case in (S.HELD_OUT if held else S.PUBLIC):
            out.setdefault(seed, {})[case] = r
    return out


def scored(rows, preset, held, tools=ALL_TOOLS):
    S.TOOLS = tools
    try:
        return S.score(preset, held, by_seed(rows, preset, held), RUNS)
    finally:
        S.TOOLS = ALL_TOOLS


def pct(x, digits=2):
    return f"{x * 100:+.{digits}f}".replace("-", "$-$").replace("+", "+")


def best_rival(case, level, one_sheet, tools=ALL_TOOLS):
    """(name, sheet lengths) of the best run of any other program on the case at the level."""
    options = [(min(RUNS[(t, level, case)]), t) for t in tools
               if (one_sheet or t != "sparrow") and (t, level, case) in RUNS]
    length, tool = min(options)
    return tool, length


facts = {"presets": {}, "sheet_only": {}, "per_case": {}, "ablation": {}, "instances": {}}
macros = {}

# ---------------------------------------------------------------- the published results
for held in (False, True):
    for preset in PRESETS:
        key = f"{preset}-{'heldout' if held else 'public'}"
        r = scored(ours, preset, held)
        facts["presets"][key] = {k: r[k] for k in ("robust_wins", "cases", "won_every_seed", "wins_per_seed",
                                                    "gap_to_best_rival", "gap_one_sheet", "gap_more_sheets",
                                                    "not_robust", "seconds_raw", "seconds_normalized",
                                                    "runs_over_level_raw", "runs_over_level_normalized", "runs_timed",
                                                    "rss_mb", "per_rival")}
        level = S.PRESETS[preset]
        cases = {}
        for case, v in r["per_case"].items():
            gaps = list(v["gap_to_best_rival"].values())
            tool, length = best_rival(case, level, v["one_sheet"])
            sheet_tool, sheet_length = best_rival(case, level, False)
            cases[case] = {"mean_gap": v["mean_gap"], "min_gap": min(gaps), "max_gap": max(gaps),
                           "seeds_won": v["seeds_won"], "robust": v["robust"], "one_sheet": v["one_sheet"],
                           "sheets": st.mode(v["sheets"].values()), "mean_length": st.mean(v["sheet_lengths"].values()),
                           "best_rival": tool, "best_rival_length": length,
                           "best_sheet_rival": sheet_tool, "best_sheet_rival_length": sheet_length}
        facts["per_case"][key] = cases
        # the five sheet nesters alone
        s = scored(ours, preset, held, tuple(t for t in ALL_TOOLS if t != "sparrow"))
        facts["sheet_only"][key] = {"robust_wins": s["robust_wins"], "won_every_seed": s["won_every_seed"],
                                    "wins_per_seed": s["wins_per_seed"], "gap_to_best_rival": s["gap_to_best_rival"],
                                    "not_robust": s["not_robust"]}

# Sparrow's strip against dunnock's sheets on the instances that need more than one sheet (the strip has no sheet
# ends to lose material at, so it is favoured there).
facts["sparrow_strip_on_multi_sheet"] = {}
for preset in PRESETS:
    level, shorter, n = S.PRESETS[preset], 0, 0
    rows = by_seed(ours, preset, False)
    for case, v in facts["per_case"][f"{preset}-public"].items():
        if v["one_sheet"] or ("sparrow", level, case) not in RUNS:
            continue
        n += 1
        best = min(RUNS[("sparrow", level, case)])
        shorter += sum(rows[s][case]["sheet_lengths"] < best for s in rows) >= 3
    facts["sparrow_strip_on_multi_sheet"][preset] = {"cases": n, "dunnock_shorter": shorter}

# A typical run against a typical run: the median of dunnock's five against the median of Sparrow's five, on every
# public instance, whatever the number of sheets (the strip has the advantage on more than one sheet).
facts["sparrow_median"] = {}
for preset in PRESETS:
    level, rows = S.PRESETS[preset], by_seed(ours, preset, False)
    entry = {"all": [0, 0], "gardeyn": [0, 0], "losses": {}}
    for case in S.PUBLIC:
        if ("sparrow", level, case) not in RUNS:
            continue
        mine = st.median(rows[s][case]["sheet_lengths"] for s in rows)
        theirs = st.median(RUNS[("sparrow", level, case)])
        for group in ("all",) + (("gardeyn",) if case.startswith("gardeyn") else ()):
            entry[group][0] += mine < theirs
            entry[group][1] += 1
        if case.startswith("gardeyn") and not mine < theirs:
            entry["losses"][case] = mine / theirs - 1
    facts["sparrow_median"][preset] = entry

facts["gap_sizes"] = {}
for key, cases in facts["per_case"].items():
    gaps = [v["mean_gap"] for v in cases.values()]
    facts["gap_sizes"][key] = {"two_percent_or_more": sum(g <= -0.02 for g in gaps),
                               "within_half_percent": sum(abs(g) < 0.005 for g in gaps),
                               "largest": min(gaps), "smallest": max(gaps)}

# The other programs: on how many of the 35 instances each has a counted row at each level.
facts["coverage"] = {}
for tool in ALL_TOOLS:
    facts["coverage"][tool] = {str(level): sum((tool, level, case) in RUNS for case in S.PUBLIC + S.HELD_OUT)
                               for level in S.LEVELS}

# ---------------------------------------------------------------- the instances
for group in ("public", "held-out"):
    for path in sorted((HERE / "work" / "instances" / group).glob("*.json")):
        data = json.loads(path.read_text())
        angles = sorted({tuple(i["orientation"]["rotation"]["angles"]) for i in data["items"]})
        facts["instances"][path.stem] = {
            "set": group, "types": len(data["items"]), "parts": sum(i["demand"] for i in data["items"]),
            "angles": [int(a) for a in angles[0]],
            "holes": sum("holes" in i["shape"] or i["shape"]["type"] != "simple_polygon" for i in data["items"])}

# ---------------------------------------------------------------- the ablation
ablation_rows = {}
for path in sorted((HERE / "ablation" / "rows").glob("*.jsonl")):
    for line in path.read_text().splitlines():
        r = json.loads(line)
        if "error" in r:
            raise SystemExit(f"{path}: a run failed: {r}")
        ablation_rows.setdefault(r["variant"], {})[(r["preset"], r["seed"], r["case"])] = r
same = [(k, ours[k]["sheet_lengths"], r["sheet_lengths"]) for k, r in ablation_rows.get("release", {}).items()]
facts["reproduction"] = {}
for preset in PRESETS:
    pairs = [(a, b) for (k, a, b) in same if k[0] == preset]
    if pairs:
        facts["reproduction"][preset] = {"pairs": len(pairs), "same_length": sum(a == b for a, b in pairs),
                                         "largest_difference": max(abs(a / b - 1) for a, b in pairs)}
release = {k: r for k, r in ablation_rows.get("release", {}).items() if k[0] == "fast"}
EXPECTED = {v: (35 if v == "first-layout" else 175) for v, _ in VARIANTS}
for variant, label in VARIANTS:
    rows = {k: r for k, r in ablation_rows.get(variant, {}).items() if k[0] == "fast"}
    if len(rows) != EXPECTED[variant] or len(release) != 175:
        continue  # a variant counts only when all its runs are there
    entry = {"label": label}
    for held in (False, True):
        group = "heldout" if held else "public"
        r = scored(rows, "fast", held)
        # length against the release build, per case the mean over the seeds (the first layout has one run)
        change = []
        for case in (S.HELD_OUT if held else S.PUBLIC):
            mine = [r_["sheet_lengths"] for (p, s, c), r_ in rows.items() if c == case]
            ref = [r_["sheet_lengths"] for (p, s, c), r_ in release.items() if c == case]
            change.append(st.mean(mine) / st.mean(ref) - 1)
        entry[group] = {"robust_wins": r["robust_wins"], "cases": r["cases"], "faults": len(r["problems"]),
                        "gap_to_best_rival": r["gap_to_best_rival"], "runs": sum(1 for k in rows if k[2] in
                                                                                    (S.HELD_OUT if held else S.PUBLIC)),
                        "length_vs_release": {"median": st.median(change), "mean": st.mean(change),
                                              "max": max(change), "longer": sum(c > 1e-12 for c in change),
                                              "shorter": sum(c < -1e-12 for c in change)}}
    facts["ablation"][variant] = entry
first = {k: r for k, r in ablation_rows.get("first-layout", {}).items() if k[0] == "fast"}
if len(first) == 35:
    facts["first_layout_seconds"] = {"max": max(r["seconds"] for r in first.values()),
                                     "median": st.median(r["seconds"] for r in first.values())}

(HERE / "facts.json").write_text(json.dumps(facts, indent=1) + "\n")

# ---------------------------------------------------------------- macros for the text
WORDS = {"fast": "Fast", "balanced": "Balanced", "thorough": "Thorough", "public": "Public", "heldout": "Heldout"}
for key, r in facts["presets"].items():
    preset, group = key.split("-")
    name = WORDS[preset] + WORDS[group]
    macros["wins" + name] = r["robust_wins"]
    macros["allseeds" + name] = r["won_every_seed"]
    macros["gap" + name] = pct(r["gap_to_best_rival"]["median"])
    macros["gapmean" + name] = pct(r["gap_to_best_rival"]["mean"])
    macros["sheetwins" + name] = facts["sheet_only"][key]["robust_wins"]
    macros["secmed" + name] = f"{r['seconds_raw']['median']:.2f}"
    macros["secmax" + name] = f"{r['seconds_raw']['max']:.2f}"
    macros["over" + name] = r["runs_over_level_raw"]
    if r["gap_more_sheets"]:
        macros["gapone" + name] = pct(r["gap_one_sheet"]["median"])
        macros["gapmore" + name] = pct(r["gap_more_sheets"]["median"])
    for tool, v in r["per_rival"].items():
        macros[f"vs{tool.replace('2', '')}{name}"] = f"{v['robust_wins_vs_best_run']} of {v['cases']}"
        macros[f"gapvs{tool.replace('2', '')}{name}"] = pct(v["gap_vs_best_run"]["median"])
for preset, v in facts["sparrow_median"].items():
    macros["sparrowmedian" + WORDS[preset]] = f"{v['all'][0]} of {v['all'][1]}"
    macros["sparrowgardeyn" + WORDS[preset]] = f"{v['gardeyn'][0]} of {v['gardeyn'][1]}"
for preset, v in facts["sparrow_strip_on_multi_sheet"].items():
    macros["strip" + WORDS[preset]] = f"{v['dunnock_shorter']} of {v['cases']}"
for variant, entry in facts["ablation"].items():
    name = "".join(w.capitalize() for w in variant.split("-"))
    for group in ("public", "heldout"):
        macros[f"abl{name}{WORDS[group]}"] = entry[group]["robust_wins"]
        macros[f"ablgap{name}{WORDS[group]}"] = pct(entry[group]["length_vs_release"]["median"])
for preset, v in facts["reproduction"].items():
    if v["same_length"] != v["pairs"]:
        raise SystemExit(f"this build's {preset} runs differ from the published rows: {v}")
    macros["repro" + WORDS[preset]] = str(v["pairs"])
done = [(v["pairs"], preset) for preset, v in facts["reproduction"].items()]
macros["reproText"] = " and ".join(f"{n} {preset}" for n, preset in done) if len(done) < 3 else \
    ", ".join(f"{n} {preset}" for n, preset in done[:-1]) + f" and {done[-1][0]} {done[-1][1]}"
macros["reproTotal"] = str(sum(n for n, _ in done))
if "first_layout_seconds" in facts:
    macros["firstmed"] = f"{facts['first_layout_seconds']['median']:.2f}"
    macros["firstmax"] = f"{facts['first_layout_seconds']['max']:.1f}"
for variant, entry in facts["ablation"].items():
    name = "".join(w.capitalize() for w in variant.split("-"))
    for group in ("public", "heldout"):
        v = entry[group]["length_vs_release"]
        macros[f"ablmean{name}{WORDS[group]}"] = pct(v["mean"])
        macros[f"ablmax{name}{WORDS[group]}"] = pct(v["max"])
macros["rssmax"] = f"{max(r['rss_mb']['max'] for r in facts['presets'].values()):.1f}"
(HERE / "numbers.tex").write_text(
    "% Written by facts.py from the benchmark rows. Do not edit.\n"
    + "".join(f"\\newcommand{{\\{k}}}{{{v}}}\n" for k, v in sorted(macros.items())))

# ---------------------------------------------------------------- tables
TABLES = HERE / "tables"
TABLES.mkdir(exist_ok=True)


def per_instance(group):
    cases = S.HELD_OUT if group == "heldout" else S.PUBLIC
    lines = [r"\begin{tabular}{lrrr" + "rlr" * 3 + "}", r"\toprule",
             r" & & & & \multicolumn{3}{c}{fast (10\,s)} & \multicolumn{3}{c}{balanced (60\,s)} & "
             r"\multicolumn{3}{c}{thorough (600\,s)} \\",
             r"\cmidrule(lr){5-7}\cmidrule(lr){8-10}\cmidrule(lr){11-13}",
             "Instance & Types & Parts & Sheets" + " & Length & Best other & Gap" * 3 + r" \\", r"\midrule"]
    for case in cases:
        info = facts["instances"][case]
        cells = [case, str(info["types"]), str(info["parts"]), str(facts["per_case"][f"fast-{group}"][case]["sheets"])]
        for preset in PRESETS:
            v = facts["per_case"][f"{preset}-{group}"][case]
            gap = f"{pct(v['mean_gap'])}"
            if v["robust"]:
                gap = r"\textbf{" + gap + "}"
            cells += [f"{v['mean_length']:.4f}", f"{SHORT[v['best_rival']]} {v['best_rival_length']:.4f}", gap]
        lines.append(" & ".join(cells) + r" \\")
        if case == "trousers":
            lines.append(r"\midrule")
    lines += [r"\bottomrule", r"\end{tabular}"]
    (TABLES / f"per-instance-{group}.tex").write_text("\n".join(lines) + "\n")


per_instance("public")
per_instance("heldout")

if facts["ablation"]:
    lines = [r"\begin{tabular}{lcrrcrrrc}", r"\toprule",
             r" & \multicolumn{4}{c}{23 public instances} & \multicolumn{4}{c}{12 held-out instances} \\",
             r"\cmidrule(lr){2-5}\cmidrule(lr){6-9}",
             r" & Robust & \multicolumn{2}{c}{Length against release} & Longer / & Robust & "
             r"\multicolumn{2}{c}{Length against release} & Longer / \\",
             r"Build & wins & median & mean & shorter & wins & median & mean & shorter \\", r"\midrule"]
    for variant, label in VARIANTS:
        if variant not in facts["ablation"]:
            continue
        e = facts["ablation"][variant]
        cells = [label]
        for group in ("public", "heldout"):
            g = e[group]
            v = g["length_vs_release"]
            if variant == "release":
                cells += [str(g["robust_wins"]), "", "", ""]
            else:
                cells += [str(g["robust_wins"]), pct(v["median"]) + r"\,\%", pct(v["mean"]) + r"\,\%",
                          f"{v['longer']} / {v['shorter']}"]
        lines.append(" & ".join(cells) + r" \\")
    lines += [r"\bottomrule", r"\end{tabular}"]
    (TABLES / "ablation.tex").write_text("\n".join(lines) + "\n")

print(json.dumps({k: {"wins": v["robust_wins"], "sheet_only": facts["sheet_only"][k]["robust_wins"],
                      "gap": round(v["gap_to_best_rival"]["median"] * 100, 2)}
                  for k, v in facts["presets"].items()}, indent=1))
print("sparrow by median:", facts["sparrow_median"])
print("gap sizes:", facts["gap_sizes"])
print("coverage:", facts["coverage"])
print("strip on multi-sheet:", facts["sparrow_strip_on_multi_sheet"])
print("reproduction:", facts["reproduction"])
print("holes in instances:", sum(v["holes"] for v in facts["instances"].values()))
for variant, e in facts["ablation"].items():
    print(variant, {g: (e[g]["robust_wins"], round(e[g]["length_vs_release"]["median"] * 100, 2), e[g]["runs"],
                        e[g]["faults"]) for g in ("public", "heldout")})
