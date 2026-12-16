"""Draws the paper's figures in a plain paper style and compiles each to a vector PDF.

    python3 figures.py [name ...]      writes figures/tikz/<name>.tex and figures/<name>.pdf

Each figure is a TikZ picture at its printed size: one unit is one point and every picture is as wide as the
paper's text block, so the type in a figure is the type of the paper (Latin Modern at 8 and 9 pt). A figure
carries no title; its caption in paper.tex does.

Every number in a chart comes from facts.json (facts.py). The layouts come from layouts/*.json: dunnock's from
make_layouts.py, the other programs' from the runs described in layouts/README.md.

Colour: one blue for dunnock, greys for everything else. No reading rests on colour alone: a robust win is a
filled mark and anything else a hollow one, every bar carries its number, and every layout its heading.

The blog-style figures of the first draft are kept in figures/brand (figures_brand.py and render.py).
"""
import json
import math
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
F = json.loads((HERE / "facts.json").read_text())
OUT = HERE / "figures"
SRC = OUT / "tikz"
SRC.mkdir(parents=True, exist_ok=True)

TW = 453.0   # the paper's text width in pt (A4 with 1 in margins)
PRESETS = (("fast", r"10\,s"), ("balanced", r"60\,s"), ("thorough", r"600\,s"))
SMALL, TINY = r"\footnotesize", r"\scriptsize"   # 9 pt and 8 pt in the paper's 11 pt class

PREAMBLE = r"""\documentclass[11pt,tikz,border=0.5pt]{standalone}
\usepackage[T1]{fontenc}
\usepackage[utf8]{inputenc}
\usepackage{lmodern}
\usepackage{textcomp}
\usetikzlibrary{arrows.meta}
\definecolor{acc}{HTML}{1F5FA8}
\definecolor{tint}{HTML}{BFD4EC}
\definecolor{wash}{HTML}{E4ECF6}
\definecolor{ink}{HTML}{1A1A1A}
\definecolor{mid}{HTML}{8A8A8A}
\definecolor{pale}{HTML}{D9D9D9}
\definecolor{faint}{HTML}{E9E9E9}
\begin{document}
\begin{tikzpicture}[x=1pt,y=1pt,line join=round,every node/.style={inner sep=0pt,text=ink}]
"""
PDFLATEX = shutil.which("pdflatex") or "/Library/TeX/texbin/pdflatex"


class Pic:
    """A picture in points, y downwards."""

    def __init__(self):
        self.c = [rf"\path (0,0) -- ({TW},0);"]   # every figure is as wide as the text block

    def raw(self, s):
        self.c.append(s)

    def line(self, x1, y1, x2, y2, style="ink,line width=0.4pt"):
        self.raw(rf"\draw[{style}] ({x1:.2f},{-y1:.2f}) -- ({x2:.2f},{-y2:.2f});")

    def rect(self, x, y, w, h, style):
        self.raw(rf"\path[{style}] ({x:.2f},{-y:.2f}) rectangle ({x + w:.2f},{-(y + h):.2f});")

    def dot(self, x, y, r, style):
        self.raw(rf"\path[{style}] ({x:.2f},{-y:.2f}) circle[radius={r}pt];")

    def text(self, x, y, t, anchor="base west", size=TINY, style=""):
        s = f",{style}" if style else ""
        self.raw(rf"\node[anchor={anchor},font={size}{s}] at ({x:.2f},{-y:.2f}) {{{t}}};")

    def block(self, x, y, width, t, size=TINY):
        """Text set ragged right in a column, its top left corner at (x, y)."""
        self.raw(rf"\node[anchor=north west,text width={width:.1f}pt,align=flush left,font={size}] "
                 rf"at ({x:.2f},{-y:.2f}) {{{t}}};")

    def legend(self, x, y, items, tag="L"):
        """items: (mark, label). A mark is TikZ code in which @ stands for the label's left end on its baseline."""
        for i, (mark, label) in enumerate(items):
            at = f"({x + 14:.2f},{-y:.2f})" if i == 0 else f"([xshift=26pt]{tag}{i - 1}.base east)"
            self.raw(rf"\node[anchor=base west,font={TINY}] ({tag}{i}) at {at} {{{label}}};")
            self.raw(mark.replace("@", f"{tag}{i}.base west"))

    def save(self, name):
        tex = SRC / f"{name}.tex"
        tex.write_text(PREAMBLE + "\n".join(self.c) + "\n\\end{tikzpicture}\n\\end{document}\n")
        run = subprocess.run([PDFLATEX, "-interaction=nonstopmode", "-halt-on-error", f"-output-directory={SRC}", str(tex)],
                             capture_output=True, text=True, cwd=HERE)
        if run.returncode:
            raise SystemExit(f"{name}: pdflatex failed\n{run.stdout[-2000:]}")
        for ext in (".aux", ".log"):
            (SRC / f"{name}{ext}").unlink(missing_ok=True)
        os.replace(SRC / f"{name}.pdf", OUT / f"{name}.pdf")
        print("wrote", f"figures/{name}.pdf")


def signed(v, digits=0):
    s = f"{v:+.{digits}f}"
    if float(s) == 0:
        return "0" if digits == 0 else s.replace("-", "+")
    return s.replace("-", "$-$")


FILLED = r"\path[fill=acc,draw=acc,line width=0.6pt] ([xshift=-7pt,yshift=2.6pt]@) circle[radius=2.1pt];"
HOLLOW = r"\path[fill=white,draw=ink!75,line width=0.6pt] ([xshift=-7pt,yshift=2.6pt]@) circle[radius=2.1pt];"
RANGE = r"\draw[ink!75,line width=0.6pt] ([xshift=-13pt,yshift=2.6pt]@) -- ([xshift=-3pt,yshift=2.6pt]@);"


def swatch(style):
    return rf"\path[{style},line width=0.35pt] ([xshift=-12pt,yshift=-0.6pt]@) rectangle ([xshift=-3pt,yshift=6pt]@);"


# ---------------------------------------------------------------- charts

def fig_gaps(name, group, lo, hi, tick, sheets):
    """A dot per instance and time limit: the mean gap over the seeds, with a line for their range. The rows are
    the same in the three panels, in the order of the gap at the first limit."""
    keys = [f"{preset}-{group}" for preset, _ in PRESETS]
    first = F["per_case"][keys[0]]
    order = sorted(first, key=lambda c: first[c]["mean_gap"])
    pic = Pic()
    row, gap = 10.0, 11.0
    px0 = 80.0 if sheets else 44.0
    pw = (TW - px0 - 2 * gap - 4) / 3
    y0 = 31.0
    y1 = y0 + row * len(order)
    pic.legend(0, 7, [(FILLED, "robust win: shorter on at least 3 of 5 seeds"), (HOLLOW, "not a robust win"),
                      (RANGE, "range over the 5 seeds; the dot is their mean")])
    if sheets:
        pic.text(57, y0 - 6, "sheets", "base")
    for i, case in enumerate(order):
        yc = y0 + row * (i + 0.5)
        pic.text(0, yc + 2.7, case)
        if sheets:
            pic.text(57, yc + 2.7, str(first[case]["sheets"]), "base")
    for j, ((preset, level), key) in enumerate(zip(PRESETS, keys)):
        x0 = px0 + j * (pw + gap)

        def sx(v, x0=x0):
            return x0 + (min(max(v, lo), hi) - lo) / (hi - lo) * pw

        r = F["presets"][key]
        pic.text(x0, y0 - 6, rf"\textbf{{{preset}}}, {level}", size=SMALL)
        pic.text(x0 + pw, y0 - 6, f"{r['robust_wins']} of {r['cases']}", "base east", SMALL)
        t = math.ceil(lo / tick) * tick
        while t <= hi + 1e-9:
            if t:
                pic.line(sx(t), y0, sx(t), y1, "faint,line width=0.3pt")
            pic.line(sx(t), y1, sx(t), y1 + 2.5)
            pic.text(sx(t), y1 + 10.5, signed(t), "base")
            t += tick
        for i in range(len(order)):
            yc = y0 + row * (i + 0.5)
            pic.line(x0, yc, x0 + pw, yc, "faint,line width=0.3pt")
        pic.line(sx(0), y0, sx(0), y1, "ink,line width=0.4pt")
        pic.line(x0, y1, x0 + pw, y1)
        for i, case in enumerate(order):
            d = F["per_case"][key][case]
            mean, low, high = d["mean_gap"] * 100, d["min_gap"] * 100, d["max_gap"] * 100
            yc = y0 + row * (i + 0.5)
            if high > lo and high - low > 0.02:
                pic.line(sx(low), yc, sx(high), yc, "ink!75,line width=0.6pt")
            win = "fill=acc,draw=acc" if d["robust"] else "fill=white,draw=ink!75"
            if mean < lo:   # off the scale: an arrowhead at the edge and the value
                pic.raw(rf"\path[{win},line width=0.6pt] ({x0 + 0.5:.2f},{-yc:.2f}) -- ({x0 + 5.5:.2f},{-yc + 2.6:.2f}) -- "
                        rf"({x0 + 5.5:.2f},{-yc - 2.6:.2f}) -- cycle;")
                pic.text(x0 + 8.5, yc + 2.7, signed(mean, 1))
            else:
                pic.dot(sx(mean), yc, 2.1, f"{win},line width=0.6pt")
    mid = px0 + (3 * pw + 2 * gap) / 2
    pic.text(mid, y1 + 24, r"Gap to the best other program (\%). Left of zero, Dunnock uses less material.", "base", SMALL)
    pic.save(name)


def fig_seeds():
    pic = Pic()
    u, bh, row = 7.6, 11.0, 16.0
    xa = 70.0
    xb = xa + 23 * u + 58
    pic.legend(0, 7, [(swatch("fill=acc,draw=ink"), "shorter on all 5 seeds"),
                      (swatch("fill=tint,draw=ink"), "on 3 or 4: still a robust win"),
                      (swatch("fill=white,draw=mid"), "on 2 or fewer")])
    pic.text(xa, 25, "23 public instances", size=SMALL)
    pic.text(xb, 25, "12 held-out instances", size=SMALL)
    y = 31.0
    for preset, level in PRESETS:
        pic.text(xa - 7, y + 8.3, rf"\textbf{{{preset}}}, {level}", "base east", SMALL)
        for x0, group, n in ((xa, "public", 23), (xb, "heldout", 12)):
            cases = list(F["per_case"][f"{preset}-{group}"].values())
            all5 = sum(v["seeds_won"] == 5 for v in cases)
            some = sum(3 <= v["seeds_won"] < 5 for v in cases)
            x = x0
            for count, fill, ink in ((all5, "fill=acc,draw=ink", "text=white"), (some, "fill=tint,draw=ink", ""),
                                     (n - all5 - some, "fill=white,draw=mid", "")):
                if count:
                    pic.rect(x, y, u * count, bh, fill + ",line width=0.35pt")
                    pic.text(x + u * count / 2, y + 8.3, str(count), "base", TINY, ink)
                x += u * count
            pic.text(x0 + u * n + 6, y + 8.3, f"{all5 + some} of {n}", size=SMALL)
        y += row
    pic.save("seeds")


def fig_ablation():
    order = ["release", "no-compaction", "coarse-outlines", "no-beam", "no-squeeze", "first-layout"]
    rows = [(v, F["ablation"][v]) for v in order if v in F["ablation"]]
    if not rows:
        print("skipped ablation (no rows)")
        return
    pic = Pic()
    u, bh, row = 4.0, 8.0, 14.0
    blocks = ((104.0, "public", 23, "23 public instances"), (304.0, "heldout", 12, "12 held-out instances"))

    def right(x0, n):   # the right edge of a block's last column
        return x0 + u * n + 6 + 40 + 48

    for x0, group, n, name in blocks:
        pic.text(x0, 9, name, size=SMALL)
        pic.text(x0, 21, "robust wins")
        pic.text(right(x0, n), 21, "length vs. release", "base east")
    y = 27.0
    for variant, e in rows:
        ours = variant == "release"
        pic.text(0, y + 7, e["label"], size=SMALL)
        for x0, group, n, _ in blocks:
            g = e[group]
            pic.rect(x0, y, u * n, bh, "draw=pale,line width=0.35pt")
            if g["robust_wins"]:
                pic.rect(x0, y, u * g["robust_wins"], bh, ("fill=acc,draw=acc" if ours else "fill=mid,draw=mid") + ",line width=0.35pt")
            pic.text(x0 + u * n + 6, y + 7, f"{g['robust_wins']} of {n}", size=SMALL)
            change = "---" if ours else signed(g["length_vs_release"]["mean"] * 100, 2) + r"\,\%"
            pic.text(right(x0, n), y + 7, change, "base east", SMALL)
        y += row
    pic.save("ablation")


# ---------------------------------------------------------------- layouts

def thin(pts, tol=0.1):
    """Drop outline points that move the drawn line by less than tol pt (Douglas-Peucker)."""
    if len(pts) < 5:
        return pts
    keep = [False] * len(pts)
    keep[0] = keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        i, j = stack.pop()
        (ax, ay), (bx, by) = pts[i], pts[j]
        dx, dy = bx - ax, by - ay
        n = (dx * dx + dy * dy) ** 0.5 or 1e-9
        best, bi = 0, -1
        for m in range(i + 1, j):
            dist = abs((pts[m][0] - ax) * dy - (pts[m][1] - ay) * dx) / n
            if dist > best:
                best, bi = dist, m
        if best > tol:
            keep[bi] = True
            stack += [(i, bi), (bi, j)]
    out = [q for q, kf in zip(pts, keep) if kf]
    return out if len(out) >= 3 else pts


def layout(name):
    return json.loads((HERE / "layouts" / f"{name}.json").read_text())


def used_end(sheet):
    return max(x for part in sheet for x, _ in part["exterior"])


def lengths(run):
    return f"{run['sheet_lengths']:.3f} sheet lengths"


def draw_sheet(pic, sheet, x0, y0, k, length=2500.0, ours=True, mark=False):
    """One sheet (or strip) with its parts; `mark` draws a heavy line at the used length."""
    sh = 1250 * k
    fill = "tint" if ours else "pale"
    for part in sheet:
        rings = []
        for ring in [part["exterior"]] + part.get("holes", []):
            pts = thin([(x0 + x * k, y0 + sh - y * k) for x, y in ring])
            if pts[0] == pts[-1]:
                pts = pts[:-1]
            rings.append(" -- ".join(f"({px:.2f},{-py:.2f})" for px, py in pts) + " -- cycle")
        pic.raw(rf"\path[fill={fill},draw=ink,line width=0.3pt,even odd rule] " + " ".join(rings) + ";")
    pic.rect(x0, y0, length * k, sh, "draw=ink,line width=0.5pt")
    if mark:
        x = x0 + (used_end(sheet) + 5) * k
        pic.line(x, y0 - 3, x, y0 + sh + 3, "ink,line width=0.9pt")


def fig_rows(name, rows, width=TW, gap=6.0, side=False):
    """rows: (heading, note, run, ours, mark). Each row is one program's layout, its sheets side by side. With
    `side` the heading stands to the right of a row, otherwise above it."""
    span = max(r[2].get("strip_length_mm") or len(r[2]["sheets"]) * 2500 for r in rows)
    nmax = max(1 if r[2].get("strip_length_mm") else len(r[2]["sheets"]) for r in rows)
    k = (width - gap * (nmax - 1)) / span
    sh = 1250 * k
    pic = Pic()
    y = 4.0
    for heading, note, run, ours, mark in rows:
        if not side:
            pic.text(0, y + 7, heading, size=SMALL)
            pic.text(width, y + 7, note, "base east", SMALL)
            y += 14
        strip = run.get("strip_length_mm")
        for i, sheet in enumerate(run["sheets"]):
            x0 = 0 if strip else i * (2500 * k + gap)
            draw_sheet(pic, sheet, x0, y, k, strip or 2500.0, ours, mark and i == len(run["sheets"]) - 1)
        if side:
            pic.text(width + 14, y + 12, heading, size=SMALL)
            pic.text(width + 14, y + 24, note, size=SMALL)
        y += sh + (12 if side else 9)
    pic.save(name)


def fig_stages(runs):
    """Three layouts of one instance side by side: (label, run)."""
    pic = Pic()
    gap = 12.0
    ws = (TW - 2 * gap) / 3
    k = ws / 2500
    sh = 1250 * k
    for i, (label, run) in enumerate(runs):
        x0 = i * (ws + gap)
        draw_sheet(pic, run["sheets"][0], x0, 4, k, mark=True)
        pic.text(x0, sh + 4 + 14, f"({'abc'[i]}) {label}", size=SMALL)
        pic.text(x0, sh + 4 + 25, lengths(run), size=SMALL)
    pic.save("stages")


def fig_layouts():
    d7, i7 = layout("gardeyn7-dunnock"), layout("gardeyn7-ironnest")
    fig_rows("layout-gardeyn7", [
        ("Dunnock, fast preset", lengths(d7), d7, True, True),
        ("ironnest, the best other program on this instance", lengths(i7), i7, False, True)])
    for path in sorted((HERE / "layouts").glob("*-dunnock-first-layout.json")):
        stage = path.name.split("-")[0]
        a, b, c = (layout(f"{stage}-dunnock-{v}") for v in ("first-layout", "no-squeeze", "release"))
        fig_stages([("First layout", a), ("After the beam fill", b), ("After squeeze and compaction", c)])
    df, pf, nf = layout("frames-dunnock"), layout("frames-packingsolver"), layout("frames-ironnest")
    fig_rows("layout-frames", [
        ("Dunnock, fast preset", lengths(df), df, True, True),
        (r"PackingSolver, 10\,s", lengths(pf), pf, False, True),
        ("ironnest", lengths(nf), nf, False, True)], gap=8.0)
    d9, s9 = layout("gardeyn9-dunnock"), layout("gardeyn9-sparrow")
    fig_rows("layout-gardeyn9", [
        ("Dunnock, fast preset", lengths(d9), d9, True, True),
        (r"Sparrow, 10\,s, one strip", lengths(s9), s9, False, False)], width=312.0, side=True)


# ---------------------------------------------------------------- method diagrams

def fig_pipeline():
    boxes = [("First layout", "bottom-left rule, three fills, holes first", "before the search", False),
             ("Beam fill", "each sheet packed again by a beam search", r"up to 30\,\% of the work", False),
             ("Load", "full sheets keep their large parts and take the others again", "fast preset only", False),
             ("Squeeze", "cut the last sheet, then separate the overlaps across sheets", "the work that is left", True),
             ("Compaction", "the last sheet slides left and down", "a budget of its own", False)]
    pic = Pic()
    gap = 13.0
    bw = (TW - gap * (len(boxes) - 1) - 1) / len(boxes)
    y, bh, rule = 1.0, 82.0, 58.0
    for i, (name, body, budget, main) in enumerate(boxes):
        x = 0.5 + i * (bw + gap)
        pic.rect(x, y, bw, bh, ("fill=wash," if main else "") + "draw=ink,line width=0.5pt")
        pic.text(x + 5, y + 12.5, rf"\textbf{{{name}}}", size=SMALL)
        pic.block(x + 5, y + 18, bw - 10, body)
        pic.line(x, y + rule, x + bw, y + rule, "ink,line width=0.3pt")
        pic.block(x + 5, y + rule + 4, bw - 10, rf"\textit{{{budget}}}")
        if i:
            pic.raw(rf"\draw[-{{Latex[length=4.2pt,width=3.6pt]}},ink,line width=0.5pt] ({x - gap + 1.5:.2f},{-(y + rule / 2):.2f}) -- ({x - 1:.2f},{-(y + rule / 2):.2f});")
    xs, xe = 0.5 + bw + gap, 0.5 + 4 * bw + 3 * gap
    yb = y + bh + 6
    pic.raw(rf"\draw[ink,line width=0.4pt] ({xs:.2f},{-yb + 3:.2f}) -- ({xs:.2f},{-yb:.2f}) -- ({xe:.2f},{-yb:.2f}) -- ({xe:.2f},{-yb + 3:.2f});")
    pic.text((xs + xe) / 2, yb + 11, "the search: it stops when its count of work is spent, and never reads a clock", "base", TINY)
    pic.save("pipeline")


def fig_bracket():
    """The bracketed no-fit polygon, from layouts/bracket.json (make_layouts.py computes it with shapely)."""
    path = HERE / "layouts" / "bracket.json"
    if not path.exists():
        print("skipped bracket (no data)")
        return
    b = json.loads(path.read_text())
    pic = Pic()
    k, base = 0.5, 143.0

    def ring(points, ox, oy, dx=0.0, dy=0.0):
        return " -- ".join(f"({ox + (x + dx) * k:.2f},{-(oy - (y + dy) * k):.2f})" for x, y in points) + " -- cycle"

    # (a) the two parts
    ox, oy = 24.0, base
    bx, by = b["b_at"]
    pic.raw(rf"\path[fill=pale,draw=ink,line width=0.5pt] {ring(b['a'], ox, oy)};")
    pic.raw(rf"\path[fill=tint,draw=ink,line width=0.5pt] {ring(b['b'], ox, oy, bx, by)};")
    pic.text(ox + 100 * k, oy - 36 * k, "$A$", "base", SMALL)
    pic.text(ox + (bx + 36) * k, oy - (by + 22) * k, "$B$", "base", SMALL)
    pic.dot(ox + bx * k, oy - by * k, 1.7, "fill=ink")
    pic.text(ox + 100 * k, base + 15, "(a)", "base", SMALL)
    # (b) the positions of B's reference point
    ox, oy = 205.0, base - 69 * k
    pic.raw(rf"\path[fill=faint,draw=ink,line width=0.5pt] {ring(b['outer'], ox, oy)};")
    pic.raw(rf"\path[fill=tint,draw=ink,line width=0.5pt] {ring(b['core'], ox, oy)};")
    pic.raw(rf"\draw[ink,line width=0.5pt,dash pattern=on 2.4pt off 1.8pt] {ring(b['true'], ox, oy)};")
    for (x, y), n in zip(b["points"], "123"):
        pic.raw(rf"\node[circle,draw=ink,fill=white,line width=0.4pt,minimum size=9.5pt,font={TINY}] at ({ox + x * k:.2f},{-(oy - y * k):.2f}) {{{n}}};")
    pic.text(ox + 55 * k, base + 15, "(b)", "base", SMALL)
    # the key
    tx, ty = 330.0, 22.0
    for kind, label in (("tint", "core polygon: inside the true region"), ("faint", "outer polygon: contains the true region"),
                        ("dash", "boundary of the true region")):
        if kind == "dash":
            pic.line(tx, ty - 2.6, tx + 10, ty - 2.6, "ink,line width=0.5pt,dash pattern=on 2.4pt off 1.8pt")
        else:
            pic.rect(tx, ty - 6.2, 10, 7, f"fill={kind},draw=ink,line width=0.35pt")
        pic.text(tx + 15, ty, label)
        ty += 12.5
    ty += 7
    for n, label in (("1", "in the core: the parts overlap, no exact test"), ("2", "between the two: the exact test decides"),
                     ("3", "outside the outer: the parts are apart, no exact test")):
        pic.raw(rf"\node[circle,draw=ink,fill=white,line width=0.4pt,minimum size=9.5pt,font={TINY}] at ({tx + 5:.2f},{-(ty - 2.7):.2f}) {{{n}}};")
        pic.block(tx + 15, ty - 7.2, TW - tx - 15, label)
        ty += 23
    pic.save("bracket")


FIGURES = {
    "gaps-public": lambda: fig_gaps("gaps-public", "public", -8.0, 3.0, 2, True),
    "gaps-heldout": lambda: fig_gaps("gaps-heldout", "heldout", -9.0, 5.0, 2, False),
    "seeds": fig_seeds,
    "ablation": fig_ablation,
    "pipeline": fig_pipeline,
    "bracket": fig_bracket,
    "layouts": fig_layouts,
}

if __name__ == "__main__":
    for key in sys.argv[1:] or FIGURES:
        FIGURES[key]()
