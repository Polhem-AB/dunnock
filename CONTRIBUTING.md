# Contributing

Issues and pull requests are welcome. For a larger change, open an issue first so that we can agree on the
approach before you spend time on it.

## Developer Certificate of Origin

Every commit must be signed off under the [Developer Certificate of Origin 1.1](https://developercertificate.org/):
by adding the line below, you certify that you wrote the change or otherwise have the right to submit it under
the project's licence (Apache-2.0).

```
Signed-off-by: Your Name <you@example.com>
```

`git commit -s` adds it. Use your real name. There is no contributor licence agreement.

## Build and test

```sh
python -m venv .venv && . .venv/bin/activate
pip install -v . pytest pytest-xdist manifold3d==3.4.1
python -m pytest -n auto tests
```

`pip install .` builds the library with CMake (through scikit-build-core) and puts it inside the package. The
tests run against the installed package. `tests/test_source_tree.py` reads `src/` and `docs/`, so run it from a
checkout.

`manifold3d` is used by the tests' own geometry checker, which measures every layout independently of the engine.
It has no wheels for musllinux; there the tests that need it are skipped.

## Rules for engine changes

- **Output bytes.** The same input, preset and seed must give the same output on every run. A change that changes
  the output for some input must say so in the pull request and in `CHANGELOG.md`, and takes a new major version.
  `tests/golden.json` holds the sha256 of the output for fixed inputs; update it only for an intended change:
  `DUNNOCK_WRITE_GOLDEN=1 python -m pytest tests/test_golden.py` records every digest on your build.
- **No clocks, no threads.** The search stops on a count of its work, never on elapsed time, and the engine runs
  on the calling thread with no thread-local data.
- **Arithmetic.** Integers and IEEE `+ - * /` and `sqrt` only: no `pow`, `hypot`, `atan2`, `exp` or other libm
  functions, whose results differ between C libraries. Clipper2's round joins are the one exception
  (`docs/engine.md`, "Determinism"). The build keeps `-O2 -ffp-contract=off -fno-fast-math` and
  no `-march`; do not change these flags.
- **Experiments** go behind a compiler flag `PNC_<NAME>` whose default is the released behaviour, listed in
  `docs/experiments.md`. `tests/test_source_tree.py` checks the list.
- **Input checks.** `dunnock_compute` must return a status code, never crash, on any buffer.

## Windows

The Windows wheel holds a `dunnock.dll` that is cross-built on Linux with Debian's MinGW-w64 GCC (package
`g++-mingw-w64-x86-64-win32`: the win32 thread model, SEH exceptions and the msvcrt runtime), in the
`debian:trixie` image that the CI pins by digest. To build the same DLL with Docker:

```sh
mkdir -p prebuilt
docker run --rm -v "$PWD:/src:ro" -v "$PWD/prebuilt:/out"   debian:trixie@sha256:9c6e381421d0f48d1b8133e573f33c185ee16cbf505eda9c4a8a4791b25ea8a6   sh /src/tools/build-windows-dll.sh /src /out
```

On Windows, the package then takes that DLL instead of compiling one; no compiler is needed:

```powershell
pip install -v . -C cmake.define.DUNNOCK_PREBUILT_LIBRARY=prebuilt/dunnock.dll
```

The CI does the same: the `windows-dll` job builds the DLL, and the `windows-wheel` job packs it and runs the tests
on Windows against it. The library links the GCC runtime statically, so `dunnock.dll` needs only Windows' own
DLLs.

A native build on Windows works too, with a MinGW-w64 GCC (win32 threads, SEH, msvcrt) first on `PATH` and Ninja
installed: `$env:CMAKE_GENERATOR = "Ninja"; $env:CC = "gcc"; $env:CXX = "g++"; pip install -v .`. Its output has
not been compared with the cross-built DLL's.

MSVC is not supported. The engine's output has been compared byte for byte between Linux GCC and MinGW GCC
builds, not with MSVC, whose code generation and floating-point defaults differ; `CMakeLists.txt` stops with an
error under MSVC. Support would need the golden test to pass with an MSVC build first.
