# dunnock

dunnock nests flat parts on rectangular sheets: it places the parts of a cutting job (laser, plasma, waterjet,
router) on as little material as it can, keeping a set distance between parts and to the sheet edges. Parts are
polygons, with holes, at any angle; a small part can go inside a hole of a larger one.

It is a C++17 library with a plain C interface and a Python package on top. The same input, preset and seed give
the same output bytes on every run of a build: the search counts its work instead of timing it.

dunnock is developed by Polhem Labs AB, which uses it in its own product. Version 2.0.0 is the first public version.

## Install

```sh
pip install dunnock
```

The wheels hold the compiled library and need no compiler. There are wheels for Linux (manylinux_2_28 x86_64 and
aarch64, musllinux x86_64), macOS (arm64 and x86_64, macOS 11 or later) and Windows (x86_64). One wheel per
platform serves every Python version from 3.10, because the package loads the library with `ctypes`.

## Use

```python
import dunnock

bracket = dunnock.Part("bracket", [(0, 0), (400, 0), (400, 100), (100, 100), (100, 400), (0, 400)], quantity=60)
frame = dunnock.Part("frame", [(0, 0), (600, 0), (600, 400), (0, 400)], quantity=5,
                     holes=[[(50, 50), (550, 50), (550, 350), (50, 350)]])
result = dunnock.nest([bracket, frame], dunnock.Sheet(2500, 1250), spacing_mm=5, edge_mm=5)

plan = result.highest_utilisation
print(len(plan.sheets), "sheets,", round(plan.utilisation * 100, 1), "% used")
for layout in plan.sheets:
    for placement in layout.placements:
        print(placement.part_id, placement.x_mm, placement.y_mm, placement.rotation_deg)
```

All lengths are in millimetres. A placement turns the part by `rotation_deg` counter-clockwise about the origin of
its drawing, then moves it so that the lower-left corner of its bounding box lies at (`x_mm`, `y_mm`);
`placement.outline` gives the placed outline directly.

A result has up to three plans:

- `highest_utilisation`: the least material.
- `planned_start_order`: the parts in the order of their `planned_start` dates, so the earliest parts are on the first
  sheets.
- `stock`: only when the first plan needs more sheets of a format than are in stock and some format has stock; it
  uses the stocked formats first.

The main settings of `dunnock.nest`:

| Setting | Meaning |
| --- | --- |
| `spacing_mm` | The least distance between two parts |
| `edge_mm` | The least distance from a part to a sheet edge |
| `rotations` | The turns a part may take: `(0, 90, 180, 270)` (default), `(0, 180)` or `(0,)` |
| `remnant_min_mm` | The narrowest free strip at the end of the last sheet that counts as a reusable remnant |
| `preset` | How much work the search spends: `"fast"` (default), `"balanced"` or `"thorough"` |
| `seed` | Picks the search's random stream; run several seeds and keep the best when there is time |
| `sheet_cost_m2` | The handling cost of one sheet in m² of material; above 0 it favours fewer, larger sheets |
| `thickness_mm`, `density_g_cm3` | Give both to get sheet and waste weights in kg |

See the docstrings (`help(dunnock.nest)`) for the rest.

### Presets

The search runs on a work count, so its time depends on the machine and the job. The presets were chosen for
about 10 s (`fast`), 60 s (`balanced`) and 600 s (`thorough`) on the largest public benchmark instances, on one
core of a cloud x86_64 machine. Small jobs end much sooner.

On the 23 public benchmark instances, on one core of a cloud x86_64 container, the median run took 8.23 s
(`fast`), 49.25 s (`balanced`) and 553.23 s (`thorough`); the longest took 13.46 s, 92.17 s and 828.44 s. 27, 15
and 30 of the 115 runs per preset took longer than their level
([benchmarks/README.md](benchmarks/README.md#times)).

### From C or C++

The library's interface is four functions in `include/dunnock.h`: `dunnock_abi_version`,
`dunnock_build_info`, `dunnock_compute` and `dunnock_free`. The input is one binary buffer
([docs/input-format.md](docs/input-format.md)); the output is JSON text ([docs/engine.md](docs/engine.md)). A CMake build installs a package config:

```cmake
find_package(dunnock 2 REQUIRED)
target_link_libraries(app PRIVATE dunnock::dunnock)
```

## Determinism

For one build of the library, the same input, preset and seed give the same output bytes on every run, on any
machine that runs that build. The engine counts its work instead of reading a clock, runs on one thread, compiles
without fused multiply-add or fast math, and its own code uses no libm function but `sqrt`. Clipper2's round
joins call `sin`, `cos`, `acos` and `atan2`, which C libraries can round 1 ulp apart
([docs/engine.md](docs/engine.md#determinism)).

Builds for different platforms have given the same bytes where this was compared: Linux x86_64 (GCC) and Windows
x86_64 (MinGW-w64 GCC). Other platforms have not been compared yet. The CI runs a golden test on every platform it
builds a wheel for, and reports any platform whose bytes differ. Do not rely on identical bytes across platforms
until that test passes for the platforms you use.

## Benchmarks

[benchmarks/README.md](benchmarks/README.md) describes how dunnock 2.0.0 was compared with six other
open-source nesting programs (Sparrow, PackingSolver, ironnest, Deepnest, SVGnest and libnest2d) on 23 public
instances (those of the Sparrow paper) and 12 held-out instances, with five seeds per preset. A robust win is an
instance on which dunnock used less material than every other program's best run on at least 3 of the 5 seeds.
The gap is dunnock's length of material over the best other program's, minus 1 (median over the instances).

| Preset | Robust wins, public | Robust wins, held-out | Gap, public | Gap, held-out |
| --- | --- | --- | --- | --- |
| fast | 19 of 23 | 12 of 12 | −0.88 % | −1.45 % |
| balanced | 18 of 23 | 12 of 12 | −0.79 % | −1.22 % |
| thorough | 20 of 23 | 8 of 12 | −0.58 % | −0.39 % |

## Build from source

You need CMake 3.16 or later and GCC or Clang with C++17. On Windows use MinGW-w64; MSVC is not supported yet
(see [CONTRIBUTING.md](CONTRIBUTING.md)).

```sh
pip install .                       # the Python package with the library inside
cmake -S . -B build && cmake --build build && cmake --install build --prefix /usr/local   # the library alone
```

## Documentation

- [docs/engine.md](docs/engine.md): what the engine does, its output and its guarantees
- [docs/input-format.md](docs/input-format.md): the input buffer of the C interface
- [docs/experiments.md](docs/experiments.md): the compiler flags of experiment builds
- [CHANGELOG.md](CHANGELOG.md)

## Licence

Apache License 2.0; see [LICENSE](LICENSE) and [NOTICE](NOTICE). dunnock includes Clipper2 by Angus Johnson
(Boost Software License 1.0). Its search follows ideas from Sparrow and PackingSolver (both MIT) and contains none
of their code.

Contributions are welcome under the Developer Certificate of Origin; see [CONTRIBUTING.md](CONTRIBUTING.md).

## Trademarks

"Polhem" is a trademark of Polhem Labs AB. The Apache License does not grant permission to use it, except to describe
where dunnock comes from (section 6 of the licence).
