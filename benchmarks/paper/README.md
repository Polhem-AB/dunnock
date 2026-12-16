# The paper's numbers and figures

The scripts and rows behind "Dunnock, an open-source nesting engine for sheet metal".

| Path | What it is |
| --- | --- |
| `facts.py` | computes the paper's numbers and tables from `benchmarks/results/2.0.0` and the ablation rows |
| `figures.py` | draws the figures from `facts.json` and `layouts/` |
| `make_layouts.py` | runs Dunnock for the layouts in the figures |
| `layouts/` | the layouts in the figures; its README says where each comes from |
| `ablation/build.sh`, `ablation/run.py` | build the release and the experiment builds, and run them on the instances |
| `ablation/rows/` | one row per run: `fast.jsonl` is the ablation and the repeat of the fast preset, `balanced.jsonl` and `thorough.jsonl` repeat the published runs on macOS arm64 |

`facts.py` needs the instances in `work/instances` beside it, with the folders `public/` and `held-out/` as
`benchmarks/Dockerfile` makes them. From this folder:

    python3 facts.py ../..
    python3 figures.py

The first writes `facts.json`, `numbers.tex` and `tables/`, and uses the standard library only. The second writes
`figures/` and needs pdflatex with TikZ and Latin Modern. Both outputs are ignored by git.
