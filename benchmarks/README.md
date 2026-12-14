# Benchmarks

This folder holds the harness that compares dunnock with six other open-source nesting programs, and the rows
behind the published figures. The harness runs locally in Docker: one image holds every program, and one shared
checker measures every layout, so no program is scored on its own report.

- `Dockerfile`: the image. It builds dunnock from this checkout and fetches every other program at a pinned
  version. No other program's code is kept in this repository.
- `harness.py`: runs the programs and checks every layout.
- `score.py`: scores dunnock's rows against the other programs' rows.
- `esicup.py`: converts the held-out instances to the JSON of Sparrow's instances.
- `instances.sha256`: the sha256 of every instance file.
- `drivers/`: the drivers that feed Deepnest and libnest2d.
- `results/2.0.0/`: the rows of the 2.0.0 results and the scores written from them.

## Instances

No instance file is kept in this repository. The image downloads them when it is built, from pinned commits, and
checks every file against `instances.sha256`.

**Public instances (23).** The 23 instances of the Sparrow paper (Gardeyn, Vanden Berghe and Wauters, "An
open-source heuristic to reboot 2D nesting research", arXiv:2509.13329): the 13 ESICUP strip-packing instances
(albano, blaz1, dagli, fu, jakobs1, jakobs2, mao, marques, shapes0, shapes1, shirts, swim, trousers) and the
paper's 10 new instances of industrial jobs (gardeyn0 to gardeyn9), as Sparrow publishes them:

- Source: https://github.com/JeroenGar/sparrow, tag `v0.3.0`, commit `c5e64b3b7a0e102de851f44c1f8dd2520a30633b`,
  folder `data/input/`.
- blaz1 is the paper's SHAPES2, the name that Oliveira, Gomes and Ferreira (2000) gave it.
- The Gardeyn instances are used in their variant with quarter turns. The variant with free rotation (the `_c`
  files) is not used, because dunnock turns parts only in steps of 90° or 180°.

**Held-out instances (12).** The ESICUP strip-packing instances that are not among the 23: dighe1, dighe2, han,
poly1a, poly2a, poly2b, poly3a, poly3b, poly4a, poly4b, poly5a and poly5b. No version of dunnock was tuned on them;
they show whether a result on the public instances carries over.

- Source: https://github.com/ESICUP/datasets, commit `154a8f006a8e72f65d734f2d1e36777f678f31f8`, licence CC0-1.0:
  `2d_irregular/dighe/dighe1.xml`, `2d_irregular/dighe/dighe2.xml`, `2d_irregular/han/han.xml` and
  `2d_irregular/poly/poly1a.xml` to `poly5b.xml`.
- `esicup.py` converts the ESICUP XML to the same JSON as Sparrow's instances: each piece's polygon moved to the
  origin and made counter-clockwise, its demand and its allowed rotations; the strip height is the board's short
  side.

**Calibration job.** The mixed job of `bench/nest_bench.py` at 1/8 scale (36 part types, 1,584 parts) on
2500 × 1250 mm sheets: dunnock's first layout without the search. It runs before and after every group of runs,
so that seconds from different machines can be compared (see Times).

## Method

- Every instance is scaled so that its strip height is 1230 mm: it fits inside the 1240 mm between the 5 mm edge
  distances of a 2500 × 1250 mm sheet. Each keeps its own rotations (0° only, 0 and 180°, or quarter turns) for
  every program. The spacing between parts is 5 mm.
- A layout counts only when the checker accepts it: every part inside the sheet by the edge distance, every pair
  of parts at least the spacing apart, every part placed. The checker allows 0.01 mm, which covers dunnock's
  4 µm allowance for round joins and the other programs' rounding.
- The measure is the length of material used: for strip packers the strip length, for sheet nesters the full
  sheets plus the used length of the last one.
- Each program runs with time limits of 10, 60 and 600 s, on one core, with five seeds where it takes a seed.
  dunnock runs its `fast`, `balanced` and `thorough` presets, which stop on a work count; their time is reported.

## Programs

| Program | Version | Licence | Notes |
| --- | --- | --- | --- |
| dunnock | this repository | Apache-2.0 | Sheets, parts in holes |
| Sparrow | v0.3.0, built from the tag | MIT | One strip; no holes in parts; one worker thread |
| PackingSolver | 0.1.1402 (PyPI) | MIT | Sheets, parts in holes; no seed |
| ironnest | 0.6.2 (PyPI) | MPL-2.0 | Sheets; no holes in parts |
| Deepnest (deepnest-next) | 1.6.0-beta.1 | GPL-3.0 | Run as the application; curve tolerance 0.05 mm |
| SVGnest | commit `1248dc2` | MIT | Run in headless Chromium |
| libnest2d | commit `663daa6` | LGPL-3.0 | No time limit and no seed; convex hulls only |

The other programs are built without `-march=native` or `target-cpu=native`, as dunnock is, so every program runs
the same instruction set.

## Running the harness

Build the image from the repository root. The first build takes about half an hour (Rust, Electron and Chromium);
after a change to dunnock only its own layers are built again.

```sh
docker build -f benchmarks/Dockerfile -t dunnock-benchmarks .
```

A quick check: every program on one instance at the 10 s level with seed 0, a few minutes.

```sh
docker run --rm -v "$PWD/runs:/runs" dunnock-benchmarks \
    python benchmarks/harness.py run /runs/smoke.jsonl --cases jakobs1 --levels 10 --seeds 0
```

In Git Bash on Windows, set `MSYS_NO_PATHCONV=1` first, so that `/runs` reaches Docker unchanged.

The full benchmark is every program on the 35 instances at the three levels, with seeds 0 to 4 for dunnock and 1
to 5 for the others. The 2.0.0 rows add up to about 250 core-hours, most of it in the 600 s level.

```sh
docker run --rm --cpus 4 -v "$PWD/runs:/runs" dunnock-benchmarks \
    python benchmarks/harness.py run /runs/all.jsonl --jobs 4
```

- `--tools`, `--cases` (names, `public` or `held-out`), `--levels` (10, 60, 600) and `--seeds` choose a part of
  it. `--jobs N` runs N groups at once; give the container N cores, so that each group has one.
- A group is a set of runs that share a machine one after the other, as the 2.0.0 runs did: dunnock alone per
  instance, preset and seed; ironnest and Sparrow per instance, level and seed, with PackingSolver in the first
  seed's group; Deepnest and SVGnest alone; libnest2d's four settings together. The calibration job runs before
  and after each group, with the group's preset and seed for dunnock's groups.
- Every run and every calibration job is its own process. A run that takes longer than 1800 s is stopped, and its
  row says so.
- Deepnest's first layout can take very long: on gardeyn9 it took 976 to 1336 s, and 10 of its 15 runs gave none
  within 1500 s. Now and then a Deepnest run never starts its search at all. The driver stops waiting for a first
  layout after 1500 s, and the row records the error.
- Each run appends one JSON row to the output file. A group already in the file is skipped, so the same command
  continues a stopped run.
- dunnock gets the bytes that the 2.0.0 runs gave it: the harness writes the engine's input buffer itself
  (`docs/input-format.md`), because the 2.0.0 runs gave the sheet without a stock count.

Score the rows, here against the other programs' 2.0.0 rows:

```sh
python benchmarks/score.py runs benchmarks/results/2.0.0/rivals --out runs
```

`score.py` reads every `*.jsonl` file under the folders it is given and writes `score.md` and `score.json`. It
needs only Python's standard library.

## Results

These are the results of dunnock 2.0.0 on the 35 instances (23 public, 12 held-out) with the three presets and
seeds 0 to 4. Each run had its own cloud x86_64 container with 1 physical core and 16 GB. The other programs' runs
come from an earlier run of the same harness on the same container size. The figures are copied from
`results/2.0.0/score.md` and `compare_rc.md`, which `score.py` writes from the rows there. They are not rounded
again.

The library measured is the 2.0.0 engine built for Linux x86_64 with GCC 14.2.1 in the pinned manylinux_2_28
image (sha256 `e1864c7fb3cd73a4207018708e52bf4386fe687c162fbfbede28e9c66b290629`). Its source is this
repository's engine. The only differences are comments and the names of the C interface, of the output keys
`format_id`, `part_id` and `part_sheets`, and of the strategy `planned_start_order`.

### Wins and gaps

A **robust win** is an instance on which dunnock's length of material is shorter than every other program's best
run at the same time limit, on at least 3 of the 5 seeds. Sparrow packs one strip, so it counts only where
dunnock's layout is one sheet. Deepnest and SVGnest runs over 1.1 times their time limit are dropped. libnest2d
has no time limit and counts at every level. The **gap** is dunnock's length over the best other program's,
minus 1: the mean over the seeds, then the median (and the mean) over the instances. A negative gap means that
dunnock uses less material.

| Preset | Set | Wins per seed (0 to 4) | Robust wins | Won on every seed | Gap to best rival, median (mean) |
| --- | --- | --- | --- | --- | --- |
| fast | public | 20/18/17/18/19 | 19 of 23 | 15 | −0.88 % (−1.93 %) |
| fast | held-out | 11/9/12/12/10 | 12 of 12 | 8 | −1.45 % (−1.55 %) |
| balanced | public | 16/20/17/18/17 | 18 of 23 | 13 | −0.79 % (−1.35 %) |
| balanced | held-out | 11/11/11/11/12 | 12 of 12 | 9 | −1.22 % (−1.25 %) |
| thorough | public | 19/20/18/20/17 | 20 of 23 | 11 | −0.58 % (−1.96 %) |
| thorough | held-out | 9/7/11/9/8 | 8 of 12 | 6 | −0.39 % (−0.48 %) |

Not won robustly (mean gap to the best rival over the seeds): fast public albano +0.001 %, blaz1 +0.387 %, mao
+0.004 %, gardeyn9 +2.477 %; balanced public dagli +0.216 %, jakobs1 −0.698 % (shorter on average, won on fewer
than 3 seeds), shapes1 +0.036 %, gardeyn4 +0.179 %, gardeyn9 +0.046 %; thorough public jakobs1 +0.036 %, shirts
+0.018 %, gardeyn1 −0.006 %; thorough held-out han +0.708 %, poly2a +0.184 %, poly2b −0.189 %, poly4b +0.462 %.

Per program (robust wins against that program's best run; gap median (mean)). A program has no row for some
instances at some levels, so the counts differ.

| Preset | Set | PackingSolver | Sparrow (one-sheet) | ironnest | Deepnest | SVGnest | libnest2d |
| --- | --- | --- | --- | --- | --- | --- | --- |
| fast | public | 20 of 22, −2.51 % (−3.89 %) | 11 of 13, −0.74 % (−0.86 %) | 17 of 18, −15.90 % | 14 of 14, −10.97 % | 8 of 8, −14.99 % | 23 of 23, −16.77 % |
| fast | held-out | 12 of 12, −2.49 % (−2.13 %) | 12 of 12, −1.69 % (−2.27 %) | 12 of 12, −23.60 % | 12 of 12, −12.98 % | 6 of 6, −19.60 % | 12 of 12, −20.55 % |
| balanced | public | 20 of 22, −1.26 % (−1.48 %) | 9 of 13, −0.46 % (−0.65 %) | 17 of 17, −11.97 % | 16 of 16, −8.91 % | 12 of 12, −11.49 % | 23 of 23, −17.52 % |
| balanced | held-out | 12 of 12, −1.41 % (−1.79 %) | 12 of 12, −1.85 % (−1.90 %) | 12 of 12, −19.87 % | 12 of 12, −12.45 % | 12 of 12, −15.67 % | 12 of 12, −22.39 % |
| thorough | public | 21 of 21, −0.80 % (−1.18 %) | 10 of 13, −0.54 % (−0.62 %) | 18 of 18, −12.55 % | 22 of 22, −9.42 % | 14 of 14, −11.25 % | 23 of 23, −18.03 % |
| thorough | held-out | 9 of 12, −0.66 % (−0.71 %) | 11 of 12, −1.64 % (−1.40 %) | 12 of 12, −19.92 % | 12 of 12, −11.83 % | 12 of 12, −13.52 % | 12 of 12, −24.16 % |

No run had a fault, an error or a missing row.

### Times

Wall seconds of the calculation in its own process on one core. Normalized seconds are the seconds divided by
the mean of two calibration runs (a fixed job run in the same container before and after each run), times 1.40.
"Over the level" counts the runs above 10, 60 or 600 s. The presets stop on a count of work, not on the clock, so
a run's seconds depend on the machine, and some runs take longer than their level.

| Preset | Set | Runs | Raw: median / max / min | Normalized: median / max / min | Over the level, raw / normalized |
| --- | --- | --- | --- | --- | --- |
| fast | public | 115 | 8.23 / 13.46 / 2.82 s | 7.73 / 13.00 / 2.90 s | 27 / 18 |
| fast | held-out | 60 | 10.21 / 13.46 / 5.08 s | 9.61 / 13.87 / 4.74 s | 32 / 24 |
| balanced | public | 115 | 49.25 / 92.17 / 38.32 s | 45.09 / 82.90 / 36.51 s | 15 / 9 |
| balanced | held-out | 60 | 49.21 / 71.82 / 31.46 s | 47.98 / 57.16 / 27.17 s | 7 / 0 |
| thorough | public | 115 | 553.23 / 828.44 / 389.60 s | 511.89 / 781.30 / 352.29 s | 30 / 16 |
| thorough | held-out | 60 | 590.01 / 777.47 / 412.16 s | 527.21 / 723.55 / 354.38 s | 29 / 19 |

The peak memory (RSS) of a run was at most 772.7 MB (thorough, public).

### Where the presets come from

Each preset holds the settings of the best experiment build at its time level in an earlier benchmark run. A
library with the presets gave the same result bytes as those experiment builds on all 525 pairs (35 instances ×
3 presets × 5 seeds), and the experiment builds gave the bytes of the earlier run on all 385 pairs that it has.
2.0.0 then changed one computation, so that `balanced` and `thorough` do not depend on the platform's `pow`: the
overlap scale (x^0.375) is three square roots, cubed. Against the library before that change, `fast` gave the
same bytes on 175 of 175 pairs, `balanced` on 46 of 175 and `thorough` on 27 of 175. Where the bytes differ, no
sheet count changed, and the mean length changed by +0.028 % (`balanced`) and −0.036 % (`thorough`).

## The 2.0.0 rows

`results/2.0.0/` holds every row behind the figures above:

- `rows/release-*.jsonl`: the shipped library, one file per preset, seed and set of instances. Each run had its
  own container, numbered in `machine`.
- `rows/rc-*.jsonl`: the release candidate, run in the same container as the shipped library on each instance,
  preset and seed: the comparison of the last paragraph. `score.py` writes it to `compare_rc.md`.
- `rivals/*.jsonl`: the six other programs' runs.
- `equivalence.json` and `run.json`: the checks and the record of that run; `libraries.json`: the two libraries;
  `experiment-builds-equivalence.json`: the check of the presets against the experiment builds.
- `score.md`, `score.json` and `compare_rc.md`: written by `score.py` from the rows.
- `manifest.json`: for each file, the sha256 of the release evidence it was copied from, its own sha256, and
  exactly what changed: the engine's name in `tool`, local paths, cloud names and ids and internal names were
  rewritten or dropped, and the rivals' files leave out the rows of earlier engine builds.

The shipped library wrote the earlier key names, so a row's `sha` (of the result bytes) differs from a run of this
checkout, while its layout is the same. To check that every file matches the manifest and that `score.py` writes
the committed scores again:

```sh
python benchmarks/score.py --check benchmarks/results/2.0.0
```
