# Experiment flags

The engine source keeps the experiments of its development behind compiler flags (`-DPNC_<NAME>=<value>`). The
released library is the build with none of them set, and each flag's default in the source is the released
behaviour. No build file in this repository sets one; `tests/test_source_tree.py` checks that, and that this page
lists every flag with the default the source has.

A build with any flag set is an experiment build: it can give other output than the release for the same input,
preset and seed. `dunnock_build_info()` reports the compiler flags of a build in `flags`, but only the ones the build
system passes in its own list; check your build command when you compare results.

## The presets

The search settings that the presets choose are input values, not compiler flags. A build that defines one of
their old flag names (`PNC_EXPLORE`, `PNC_WORK_SCALE`, `PNC_SEED` and the others below) stops with an error, so
that no build differs from its preset unnoticed. The values (`src/nest_types.hpp`, `SearchConfig`); a setting a
preset does not list has the default in the first column:

| Setting | Default | `fast` | `balanced` | `thorough` | Meaning |
| --- | --- | --- | --- | --- | --- |
| `explore` | 0 | 80 | 80 | 100 | Percent of the squeeze's work for an exploration phase; 0: none |
| `explore_late` | 0 | 1 | 1 | 1 | The exploration starts at the first failed try at the smallest cut (1) or where the squeeze would give up (2), instead of at the start (0) |
| `extra` | 0 | 60 | | | Percent of the squeeze's own work for an extra phase after it; 0: none |
| `fine` | 0 | 50 | | | Percent of the extra phase's work for no-fit polygons of the finest outlines |
| `starts` | 0 | 5 | | | Percent of the search's work for each further first layout's brief squeeze; 0: none |
| `loss` | 0 | 1 | 1 | 1 | The separation's cost of an overlap: bit 1 scales the depth by the hull areas, bit 2 floors it |
| `loss_exp` | 2 | | 3 | 3 | With `loss` bit 1, the scale is (hull area a × hull area b)^(`loss_exp` / 8) |
| `samples_global` | 12 | 50 | 50 | 50 | The separation's uniform samples per move |
| `samples_near` | 12 | 25 | 25 | 25 | Its samples near the part per move |
| `load` | 0 | 40 | | | Percent of the search's work for loading the full sheets again before the squeeze; 0: none |
| `load_tail` | 0 | 25 | | | No load when the last sheet ends before that percent of its length; 0: no gate |
| `sq_types` | 64 | 200 | 200 | 200 | At most this many part types move in the squeeze |
| `persist` | 0 | | 1 | 1 | The squeeze does not give up while it gains, and explores again |
| `dist_work` | 0 | | 2 | 2 | An overlap's distance counts the edges it scanned (1, 2) instead of all its edges (0) |
| `work_m` | 255 | | 280 | 370 | The work limit in millions of counted units, before the work scale |
| `work_scale` | 1 | | 7 | 58 | Times the work limit, the no-fit build bound and the outline-fidelity work |
| `cut_end` | 2 | | 1 | 1 | The squeeze's smallest cut, per mille of the used length |
| `compress` | 0 | | | 20 | Percent of the squeeze's work kept for a compression after it; 0: none |
| `stagnate` | 0 | | | 30 | Percent of a one-sheet squeeze's work without a shorter layout after which it starts again from its first layout, on another random stream |
| `swap` | 0 | | | 6 | The exploration's swap of two large parts: bit 1, each takes the other's turn; bit 2, the parts under the new places move to the places left; bit 4, only for a plan of one sheet |

The input's `seed` shifts the squeeze's random stream; 0 is the presets' own stream.

## Compiler flags

| Flag | Default | What a value does |
| --- | --- | --- |
| `PNC_BEAM_SHARE` | 30 | Percent of a strategy's search work for the beam fill |
| `PNC_BEAM_WIDTH` | 64 | The beam fill's widest beam |
| `PNC_BEAM_TYPES` | 3 | The beam fill's part types per level |
| `PNC_FIDELITY` | 130000000 | The counted work the finer no-fit outlines may cost (times the work scale); 0 switches the finer outlines off |
| `PNC_COMPACT` | 3 | The compaction of the last sheet after the search; 0 switches it off |
| `PNC_PATHS` | 1 | The squeeze's work split over that many paths, the best kept |
| `PNC_RESTART` | 0 | The paths run one after another, each until the squeeze gives up |
| `PNC_FINE_MAIN` | 0 | Fine no-fit polygons from the squeeze's start |
| `PNC_STARTS_TYPES` | 3 | The further first layouts (`starts`) only for inputs of at most that many part types |
| `PNC_CONSTRUCT` | 0 | A bit mask of further first layouts the search packs after the drawing's order, each kept when the plan is better: elongated parts lengthwise only, across only, the longest side first, the widest narrow side first |
| `PNC_CONSTRUCT_BEAM` | 25 | Percent of the beam share each such layout's beam fill may spend |
| `PNC_CONSTRUCT_ONLY` | 0 | Diagnosis: the search ends after its first layouts |
| `PNC_DIAG_START` | 0 | Diagnosis only: compiles the test entry `dunnock_compute_from`, the search from a given layout (`src/diag_start.inc`) |
| `PNC_DIAG_SEP` | 0 | Diagnosis only: compiles the test entry `dunnock_diag_separate`, the squeeze's separation alone from a given layout on a fixed sheet until a wall-clock time (`src/diag_sep.inc`) |
| `PNC_LOAD_KEEP` | 30 | With `load`: each sheet but the last keeps its parts of at least that percent of its largest part's area; every other part is offered again, largest first |
| `PNC_LOAD_TRY` | 4 | With `load`: millions of units to separate each offered part on its sheet |
| `PNC_LOAD_SAME` | 1 | With `load`: the loaded plan must have as many sheets as the plan it replaces |
| `PNC_LOAD_DUEL` | 30 | With `load`: percent of the work left for each of two brief squeezes, the plan before and the loaded one, before the better goes on |
| `PNC_LOAD_LAST` | 1 | With `load`: the squeeze of a loaded plan moves its last sheet only |
| `PNC_LOAD_FLOOR` | 0 | With `load`: parts under that percent of a sheet's largest part are not offered to it |
| `PNC_LOAD_AREA` | 0 | Load and reload do nothing when the parts' area is at most that percent of the largest sheet |
| `PNC_RELOAD` | 0 | Percent of the work left kept back to load the full sheets again after the squeeze and squeeze the new last sheet alone; kept when shorter |
| `PNC_RELOAD_ROUNDS` | 1 | The kept-back work split into that many reloads of the best plan so far |
| `PNC_SAMPLES_TOUCH` | 16 | The separation's samples per move that touch another part at a vertex of their no-fit polygon |
| `PNC_PATIENT` | 0 | Sparrow's patience rule: a round counts as stalled unless the lowest overlap fell by 2 % or more, and a strike period that brought it down by 2 % or more clears the strikes |
| `PNC_STALL` | 60 | Rounds without a new lowest total overlap that make a strike |
| `PNC_EXPLORE_STEP` | 10 | The exploration's cut of the last sheet, per ten thousand of its used length |
| `PNC_EXPLORE_AFTER` | 0 | The failed tries in a row at the smallest cut before the exploration starts; 0: as `explore_late` says |
| `PNC_FLOOR` | 0 | The first that percent of the squeeze's work runs without exploration; the exploration and persistence take the rest |
| `PNC_TRADE` | 0 | A large part of the last sheet changes places with a smaller part of an earlier sheet |
| `PNC_PRE` | 0 | Earlier sheets are squeezed first |
| `PNC_POOL_TRIES` | 0 | A pool of near-feasible layouts: a try that does not come apart leaves its layout of least overlap in the pool, and the next that many tries at the same length start from a pool layout with two parts swapped |
| `PNC_POOL_SHARE` | 1000 | The pool is used at cuts of at most that share, per mille |
| `PNC_SEND_EVERY` | 0 | Parts beyond the cut go to another sheet |
| `PNC_POLES` | 0 | Prototype: at most that many inscribed circles per part type, and a separation that first runs on their overlap, then on the no-fit depth |
| `PNC_POLE_AMOUNT` | 0 | With poles: the no-fit polygon decides whether a pair overlaps, the poles how much |
| `PNC_DIVIDE` | 0 | Prototype: percent of the squeeze's work that first moves parts of the last sheet to earlier sheets, each sheet then separated with its parts locked to it |
| `PNC_LOSS_EPS` | 10 | With `loss` bit 2: the floor, per mille of the larger box diagonal |
| `PNC_GLS_LO` | 12 | After a round, the weight of an overlapping pair grows by `GLS_LO` + (`GLS_HI` − `GLS_LO`) × its overlap / the deepest overlap, in tenths |
| `PNC_GLS_HI` | 20 | See `PNC_GLS_LO` |
| `PNC_GLS_DECAY` | 95 | After a round every weight decays towards 1 by that per cent |
| `PNC_ENERGY_WORK` | 0 | Each pose the separation scores also counts `PNC_ENERGY_FIXED` units plus one per that many parts on its sheet; 0: off |
| `PNC_ENERGY_FIXED` | 1 | The fixed units of `PNC_ENERGY_WORK` |
| `PNC_COMPRESS_FROM` | 500 | With `compress`: the first cut, per million of the last sheet's used length |
| `PNC_COMPRESS_TO` | 10 | With `compress`: the cut it falls to as the work is spent |
| `PNC_COMPRESS_SPLIT` | 1 | With `compress`: the cut is made at a place drawn for each try, every part right of it moving left |
| `PNC_SPLIT` | 0 | How a cut reaches the parts: bit 1, before a cut of the search every part right of a place drawn for that try moves left by the cut; bit 2, the same for the exploration's cuts at the middle of the used length; bit 4, at a drawn place; bit 8, only for a plan of one sheet; bit 16, only in a try that follows a failed one |
| `PNC_SPLIT_SHARE` | 1000 | Bit 1's shift only at cuts of at most that many per mille |
| `PNC_CUT_STRIKES` | 3 | The strikes that end a try of the search at a cut above the smallest |
| `PNC_STAGNATE_SHEETS` | 1 | `stagnate` applies to plans of at most that many sheets |
| `PNC_SQ_MANY` | 48 | The part types on the moving sheets above which a measure of the squeeze counts as half as much work again |

Two flags take no value:

- `PNC_CHECK_ORACLE`: every quick collision verdict is checked against the exact test, and every candidate the
  free-cell map skips is tested exactly. Slow; for checking the engine.
- `PNC_PROFILE`: per-phase counters and timers go to stderr after each calculation. In such a build some
  constants and preset values can also be set at run time through environment variables named `PNC_<NAME>`
  (`src/profile.hpp`, `PNC_TUNE`). A build without `PNC_PROFILE` reads no environment variable.

The identity values `DUNNOCK_VERSION`, `DUNNOCK_SOURCE_SHA256`, `DUNNOCK_DEPENDENCIES` and `DUNNOCK_FLAGS` are not
experiments: `CMakeLists.txt` sets them for `dunnock_build_info()`.
