# The engine

This page is the engine's contract: what one call computes, what the output holds, and what holds for every
result. The input buffer is in [input-format.md](input-format.md), the compiler flags of experiment builds in
[experiments.md](experiments.md).

## Overview

One call of `dunnock_compute` takes the parts, the sheet formats and the settings, and returns up to three plans
("strategies"). Each plan fills sheets one after another: the bottom-left fill places the parts' outlines, small
parts go into the holes of larger ones, and a counted search then looks for a plan with fewer sheets or a shorter
last sheet. There is no limit on the number of sheets: each new sheet places at least one part, so a fill always
ends. A part that fits on no format is reported as not fitted.

The strategies:

- `highest_utilisation`: the parts in order of area, largest first.
- `planned_start_order`: the parts in order of their planned start (earliest first, parts without a date last), so the
  earliest parts are on the first sheets.
- `stock`: computed only when `highest_utilisation` needs more sheets of some format than it has in stock and
  some format has stock (a format without a stock count counts as 0 in stock). It takes the best single format
  that holds everything within its stock, else a mix of the stocked formats, counting the stock down.

## The C interface

`include/dunnock.h` declares four functions:

- `int32_t dunnock_abi_version(void)`: the input version the library reads (6).
- `const char* dunnock_build_info(void)`: a static JSON object with `version`, `source_sha256` (over the source tree
  the library was built from), `dependencies`, `compiler`, `flags` (the compiler flags the build system passed) and
  `presets`.
- `int32_t dunnock_compute(const uint8_t* input, int64_t size, char** result)`: computes the plans; returns a status
  code ([input-format.md](input-format.md#status-codes)). Only status 0 sets `*result`.
- `void dunnock_free(char* text)`: frees a result.

The engine runs on the calling thread and keeps no thread-local data. No C++ exception crosses the interface.

## Output

The result is UTF-8 JSON text: an array of plan objects, `highest_utilisation` first, then `planned_start_order`, then
`stock` when it runs. Every double is written with `%.17g`, with `.0` added to a whole number so that it reads back
as a float. Ids are written as given.

| Key | Holds |
| --- | --- |
| `strategy` | `highest_utilisation`, `planned_start_order` or `stock` |
| `sheets` | The sheets in order: `format_id` (the format's id from the input), `length_mm`, `width_mm`, `placements` and `utilisation` (placed part area over sheet area) |
| `utilisation` | Part area over the area of the sheets used, less the remnant |
| `sheet_kg`, `waste_kg` | The weight of the sheets used and of what is not parts or remnant; `null` without a density |
| `remnant` | The free strip at the right end of the last sheet: `length_mm`, `width_mm`, `kg`; `null` when the strip is narrower than `remnant_min_mm` or 0 |
| `part_sheets` | Per part id, the 1-based numbers of the sheets that hold that part, in order of the ids |
| `not_fitted` | `{"part_id", "count"}` per part with copies that fit on no format |
| `stock_status` | `parts_do_not_fit` when some part did not fit, else `must_order` when the plan uses more sheets of a format than its stock, else `stock_suffices` |

A placement is `{"part_id", "x_mm", "y_mm", "rotation_deg"}`: `part_id` is the part's id from the input.
To place the part, turn its drawing by `rotation_deg` counter-clockwise about the origin, then move it so that
the minimum of its bounding box lies at (`x_mm`, `y_mm`). `rotation_deg` is an integer quarter turn, or, for a part
that was straightened (below), a double in [0, 360) at 1e-6°.

## Settings

- `spacing_mm` between parts (above 0, at most 1000), `edge_mm` from a part to the sheet edge (0 to 1000).
- The rotation step: 90 allows turns of 0, 90, 180 and 270°, 180 allows 0 and 180°, 0 allows none. Under 180 and
  0 nothing is turned, so the drawing's direction (grain, brushing) is kept.
- `remnant_min_mm`: the narrowest free strip on the last sheet that counts as a remnant (0 to 1e6).
- `sheet_cost_m2`: each sheet's handling cost in m² of material (0 to 1000). Each new sheet takes the format and
  fill with the most part area per cost, the cost being the sheet's area plus `sheet_cost_m2`; the stock strategy
  compares its single-format plans the same way. This is the greedy step towards the least material area plus
  cost times sheets for the whole job. At 0, the default, the comparison is by utilisation alone. A larger value
  favours fewer, larger sheets. The reported utilisation is always material utilisation.
- `thickness_mm` and an optional `density_g_cm3`, for the weights.
- The switches `normalise` and `search`, the `preset` and the `seed` (below).

## Geometry

The engine works in integers at 1 µm (Clipper2's `Paths64`).

- A part's outline is inflated by half the spacing with round joins (arc tolerance 2 µm). Its bounding box lies
  more than the edge distance inside each sheet edge (touching counts as a collision), and two parts collide when
  their inflated outlines share area. Round joins lie at most 2 µm inside the arc, so two placed outlines are at
  least the spacing minus 4 µm apart.
- Holes: a placed part's solid is its inflated outline minus its holes, each shrunk by half the spacing. A part
  whose inflated outline lies inside one shrunk hole does not collide with that part, so a part in a hole keeps
  the spacing to the hole's edge. A part is never placed around a part already on the sheet.
- A hole is used when it is a simple polygon at 1 µm, lies inside the outline and shares no area with an earlier
  used hole of the part; any other hole is ignored and the part is solid there. A part's area is its outline minus
  its used holes; the parts are ordered by outline area, so a ring comes before what fits in it.
- Cleaning: a part that is a simple polygon as drawn (checked at 1/1024 µm) but not at 1 µm, because rounding made
  two of its edges touch or cross, is packed as the union of its rounded ring grown by 2 µm with miter joins, when
  that is one simple ring. The packed outline then holds the drawn part. A ring that crosses itself as drawn does
  not fit, nor does a part with a coordinate beyond 1e6 mm.

### Straightening

Under the 90 setting, and only with `normalise` on, each part type is first turned so that its minimum-area
bounding rectangle is axis-parallel, its holes with it, when that rectangle is at least 1 % smaller than the
part's axis-parallel bounding box. A rectangle, an L drawn square, a disc, a ring or a right triangle drawn on its
legs is not turned.

- The rectangle comes from the convex hull of the outline at 1 µm, one candidate per hull edge (rotating calipers,
  exact integer projections). Of its four side directions the one nearest the x axis is taken, so the angle lies
  in (−45°, 45°]. It is rounded to 1e-6°; one that rounds to 0 is no turn.
- The turn is computed as (x dx + y dy, −x dy + y dx) / L for the hull edge (dx, dy), L = √(dx² + dy²), and the
  angle as −atan(dy / dx) with + − × ÷ and √ only, so no libm function enters.
- The engine packs that turn rounded to 1 µm, with the outline grown and each hole shrunk by
  ⌈√2 + √2 · 0.5e-6° · diagonal + 0.05⌉ µm (2 µm below a 30 m diagonal). That covers both roundings and the error
  of the rounded angle: a reader that turns the drawn part by `rotation_deg` in floating point and puts its
  bounding-box minimum at (`x_mm`, `y_mm`) gets a part inside the packed one, so the spacing and edge guarantees
  hold for it. A hole whose shrunk ring is not one simple ring is not used.
- `rotation_deg` is the quarter turn plus the straightening angle (+360 when negative). Areas are the drawn
  part's.

With `normalise` off a part takes its drawing's quarter turns only, as a benchmark instance with fixed rotations
needs.

### Turn order

The turns of a part that is not a rectangle are tried in the order of the turned outline's centroid, lowest
first, then leftmost, then the turn; a turn that repeats an earlier one in that order is left out. So the same
part drawn turned by a quarter turn is tried in the same directions on the sheet. A turn whose inflated outline,
simplified outline and holes are, as sets of edges, those of an earlier allowed turn (a rectangle at 180°, a
square, a ring) is not tried. A rectangle keeps the order 0, 90, 180, 270.

## The first layout

Each sheet is filled with the bottom-left rule: each part goes to the free candidate position lowest, then
leftmost. Candidates are the corners right of and above placed parts, positions inside the holes of placed parts
(the lowest-left corner of each shrunk hole, its leftmost point on seven lines through its height, centred
positions, and the positions where the part touches the hole from inside), and, for parts that are not their own
bounding box, the vertices of no-fit polygons.

- Fills per sheet: when some part is not its own bounding box or has a usable hole, each trial sheet is filled
  three times: the box fill (bounding-box candidates), the shape fill (true-shape candidates, each part at the
  bottom-left free spot over its turns) and the length fill (the turn whose spot leaves the shortest used length,
  after Minimum Length by Abeysooriya, Bennell and Martinez-Sykora, 2018). The fill that places more large parts
  (a larger sum of area^1.5) is taken; on a tie the one that ends further left, then the earlier of box, shape and
  length. The formats are then compared by part area per cost (above).
- Holes first: in the shape and length fills, a part first tries the positions inside the holes of placed parts
  that can hold it; only when none is free does the bottom-left choice over all candidates follow.
- An input of rectangles without holes takes the box fill only.
- No-fit polygons: the outlines are simplified (Ramer-Douglas-Peucker from 0.5 mm, to at most 40 vertices and 8
  convex pieces; 80 and 16 for inputs of at most 48 part types), each with a bound on its distance from the true
  outline. Per pair of part types and turn difference one Minkowski sum is built from convex pieces (ear clipping,
  Hertel-Mehlhorn) and kept; the other turns are that sum turned and moved exactly. Each sum gives a core polygon
  (inside the region where the inflated outlines share area), an outer one (holding that region) and a proposal
  polygon for candidates.
- Collision test: per nearby placed part, quick verdicts first (inner boxes, the core and outer polygons, a
  vertex test), and the exact Clipper2 intersection only between them. Every answer is the exact one; builds with
  `-DPNC_CHECK_ORACLE` check each quick verdict against the exact test.
- Free-cell map: a turn that would make many candidates first maps where on the sheet it can be free, on 2.5 mm
  cells (larger for formats over 4096 cells long). It refuses only what the exact test refuses, so no result
  changes.
- Memory and work bounds, all counts and never the clock: no-fit polygons are kept up to 192 MB of data, the least
  recently used dropped and built again when asked (the same data, so the same answers); at most 30,000 no-fit
  sums times the preset's work scale are built per call, after which the sheets that follow take the box fill
  only; and once the first layout has spent 700,000,000 work units (counted double above 48 part types), parts
  are tested as their boxes and no search follows. Each of these keeps the layout legal and only makes it looser.

## Search

With `search` on, when some part is not a rectangle or has a usable hole, the first layout of every strategy is
followed by a search on the work that is left. Inputs of rectangles without holes never enter the search, so the
preset and seed do not change their output.

- **Counted work.** Collision tests, no-fit sums, free-cell maps, overlap measures and state copies add fixed
  amounts to a counter; the search runs while it is below the preset's work limit. So the result does not depend
  on the machine's speed. `highest_utilisation` takes 65 % of the work left, `planned_start_order` the rest, the stock
  strategy what remains; two strategies with the same part order (no planned dates) share one search.
- **Beam fill.** The plan is packed again with one more fill per sheet: a beam search over partial sheets (after
  PackingSolver's tree search; own code). A node is a partial sheet; its children place a part of one of the
  first 3 part types in order at every free candidate of every allowed turn, each accepted by the exact test.
  Each level keeps its best nodes, ranked by part area per used length, then the waste behind a skyline. Widths
  1, 2, 4 and so on to 64 run while the sheet's share of the beam work (30 % of the strategy's) lasts. The plan is
  then packed once more with the parts' turns in the drawing's order, and that plan stands when it is better.
- **Squeeze.** After Sparrow's separation search (own code). The parts of the last sheet, and of as many sheets
  before it as hold at most 400 parts of at most 200 part types, move again. The last sheet's used length is cut
  by 4 % (halved after a failure, down to the preset's smallest cut), the parts beyond it are moved inside or to
  another sheet, and overlaps are removed by a guided local search: each overlapping part moves to the pose of
  least weighted overlap among sampled poses and a coordinate descent from the best, and the weight of a pair that
  still overlaps grows. The overlap of two parts is how deep their relative position lies inside the pair's outer
  no-fit polygon. A try counts only when no pair overlaps and every sheet that moved is rebuilt part by part
  through the exact test; else the last accepted layout stands. Failed tries swap parts and, now and then, kick
  the layout open. The presets add an exploration phase, restarts, loads of earlier sheets and a compression phase
  ([experiments.md](experiments.md#the-presets)).
- **Compaction.** After the search the last sheet's parts slide left and down as far as the exact test accepts,
  on a work budget of its own. A part in another part's hole stays there.

A plan from the search replaces the first layout only when it is better: fewer parts left over, else less material
and handling cost, else a shorter used length on the last sheet. So the search never makes a plan worse, and the
last sheet, or a job's only sheet, is packed for the longest remnant.

### Presets and seed

The input's `preset` sets the search's settings ([experiments.md](experiments.md#the-presets)):

| Preset | Work limit | No-fit sums | Tuned for |
| --- | --- | --- | --- |
| 0 `fast` | 255 million units | 30,000 | about 10 s |
| 1 `balanced` | 1,960 million units | 210,000 | about 60 s |
| 2 `thorough` | 21,460 million units | 1,740,000 | about 600 s |

The times are what the presets were tuned for on the largest public benchmark instances, on one core of a cloud
x86_64 machine; small jobs end much sooner.

The `seed` shifts the squeeze's random stream, a 64-bit integer mixer. With `search` off no preset runs a
search, but the preset's work scale still multiplies the first layout's budget of no-fit sums: a first layout that
would build more than 30,000 sums can differ between `fast` and the other presets.

## Determinism

The same input, preset and seed give the same output bytes on every run of one build:

- the search counts work and never reads a clock;
- one thread, no thread-local data, and a seeded generator;
- the arithmetic is integers and IEEE + − × ÷ and `sqrt` (correctly rounded). The engine's own code calls no
  other libm function, because those can differ by an ulp between C libraries. (A `pow` in an early 2.0.0 build
  gave results 1 ulp apart between glibc and MinGW on 5,498 of 3,998,577 sampled values, and other bytes for
  `balanced` on Windows than on Linux.) The overlap scale x^0.375 of `balanced` and `thorough` is three square
  roots, cubed. Clipper2, which is linked in, calls `acos`, `sin`, `cos` and `atan2` for its round joins; sampled
  as Clipper2 calls them, glibc and MinGW gave results 1 ulp apart on 251 (`sin`), 233 (`cos`), 237 (`atan2`)
  and 0 (`acos`) of 1,000,000 values each. Clipper2 rounds the offset outlines to whole µm;
- the build uses `-O2 -ffp-contract=off -fno-fast-math` and no `-march`, so the compiler fuses no multiply-add and
  picks no instructions by machine.

Outputs of different builds have been compared byte for byte between Linux x86_64 (GCC) and Windows x86_64 (MinGW
GCC) only. The CI runs the golden test (`tests/test_golden.py`) on every platform it builds a wheel for and
reports a platform whose bytes differ.

## Files

| Path | Holds |
| --- | --- |
| `include/dunnock.h` | The C interface and its status codes |
| `src/engine.hpp`, `src/input.cpp` | The input layout and `compute`; the input reader |
| `src/nest_types.hpp` | Constants, bounds, data types and the presets (`SearchConfig`) |
| `src/geometry.hpp`, `src/geometry.cpp` | Integer geometry: predicates, turning, outlines, convex pieces and sums, inner boxes |
| `src/normalise.hpp`, `src/normalise.cpp` | Straightening and cleaning |
| `src/nest_engine.hpp` | The engine class, the grid of placed parts and the fill's state |
| `src/shape.cpp` | The parts as turns: inflated outlines, simplified outlines, usable holes, repeated turns |
| `src/nfp.hpp`, `src/nfp.cpp` | The no-fit and inner-fit polygon cache of one call |
| `src/raster.hpp`, `src/raster.cpp` | The free-cell map |
| `src/collide.cpp` | The collision test: quick verdicts, the hole test, the exact test |
| `src/fill.cpp` | The candidates and the fill of one sheet |
| `src/beam.cpp` | The beam fill |
| `src/squeeze.cpp` | The squeeze |
| `src/pack.cpp` | The format and fill per sheet, the strategies, the plan comparison and the search's work shares |
| `src/result_json.cpp` | The output JSON |
| `src/profile.hpp`, `src/profile.cpp` | Per-phase counters for `-DPNC_PROFILE` builds |
| `src/diag_sep.inc`, `src/diag_start.inc` | Test entries compiled only with `-DPNC_DIAG_SEP=1` or `-DPNC_DIAG_START=1` (experiments.md); not exported by the release build |
| `src/abi.cpp` | The exported functions and the build information |
