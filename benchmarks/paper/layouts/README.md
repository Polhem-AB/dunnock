# Layouts behind the figures

Each file is one layout: `sheets` is a list of sheets, each a list of placed parts with an `exterior` ring and
`holes`, in millimetres on a 2500 × 1250 mm sheet.

| File | Program and run | Where it comes from |
| --- | --- | --- |
| `gardeyn7-dunnock.json` | Dunnock 2.0.0, fast preset, seed 0 | `make_layouts.py`; 1.816068 sheet lengths, equal to the benchmark row |
| `gardeyn9-dunnock.json` | Dunnock 2.0.0, fast preset, seed 0 | `make_layouts.py`; 0.828966, equal to the benchmark row |
| `frames-dunnock.json` | Dunnock 2.0.0, fast preset, seed 0 | `make_layouts.py`; the repository's case "frame 600x400 + 4 plates per hole" (18 frames, 72 plates); 1.486002 |
| `shapes1-dunnock-first-layout.json` | Dunnock 2.0.0, search off | `make_layouts.py --stage shapes1`; 0.978649 |
| `shapes1-dunnock-no-squeeze.json` | Dunnock 2.0.0 built with `-DPNC_CONSTRUCT_ONLY=1`, fast, seed 0 | same; 0.882598 |
| `shapes1-dunnock-release.json` | Dunnock 2.0.0, fast preset, seed 0 | same; 0.702938, equal to the benchmark row |
| `gardeyn7-ironnest.json` | ironnest 0.6.2, 250 samples, seed 1 | a laptop run under the benchmark's rules; 1.9455454, the same length as ironnest's benchmark row for that seed and its best of five |
| `gardeyn9-sparrow.json` | Sparrow 0.3.0, 10 s, seed 1 | a laptop run under the benchmark's rules; 0.8122, inside the range of its five benchmark runs (0.806 to 0.821). The benchmark rows hold no layouts, so the picture is not one of those five runs |
| `frames-packingsolver.json` | PackingSolver 0.1.1402, 10 s | a laptop run under the benchmark's rules; 1.488. Not a benchmark instance |
| `frames-ironnest.json` | ironnest 0.6.2, 250 samples | a laptop run under the benchmark's rules; 2.448 on three sheets. Not a benchmark instance |
| `bracket.json` | none | the schematic of the collision test: an L-shaped part, a four-sided part, their Minkowski sum and two offsets of it. The band is drawn wider than the engine's |

The laptop runs of the other programs are for the pictures only. No number in the paper's tables comes from them.
