# Changelog

The version is the engine's. The major version changes with the C interface's ABI version or with any change to
the output for the same input, preset and seed; such a change is listed here with the cases it affects.

## 2.0.0 (unreleased)

The first public version.

- Presets: the input selects how much work the search spends, `fast`, `balanced` or `thorough`, and a 64-bit
  seed for the search's random stream (ABI version 6). Earlier input versions are refused.
- The engine keeps no thread-local data, and its own code calls no libm function but `sqrt`: the overlap scale
  of `balanced` and `thorough` is computed with square roots, not `pow`, whose result differed by 1 ulp between
  glibc and MinGW on some values.
- The build: CMake with scikit-build-core, the wheel tagged `py3-none-<platform>`, Clipper2 vendored at a pinned
  commit, and a CMake package config for C and C++ users. The Windows DLL is cross-built with MinGW-w64 GCC in a
  pinned Debian image.
- The C interface is `include/dunnock.h` (`dunnock_abi_version`, `dunnock_build_info`, `dunnock_compute`,
  `dunnock_free`). The output names a sheet's format `format_id` and a placed part `part_id`, and maps each part
  to its sheets in `part_sheets`. The second strategy, `planned_start_order`, places the parts in the order of
  their `planned_start`.
