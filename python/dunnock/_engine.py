from __future__ import annotations

import ctypes
import functools
import json
import os
import struct
from collections.abc import Iterable
from datetime import date
from pathlib import Path
from typing import Literal

from ._errors import EngineError, InvalidInputError
from ._inputs import U64_MAX, Part, Sheet, number, whole
from ._results import Result, parse_result

Preset = Literal["fast", "balanced", "thorough"]

#: The input layout this module writes: DUNNOCK_ABI_VERSION in the engine's `include/dunnock.h`.
ABI_VERSION = 6
#: The library file a wheel ships next to this module, per platform.
_LIBRARY_NAMES = ("libdunnock.so", "libdunnock.dylib", "dunnock.dll")
_PRESETS = {"fast": 0, "balanced": 1, "thorough": 2}
_ROTATION_STEPS = {frozenset({0, 90, 180, 270}): 90, frozenset({0, 180}): 180, frozenset({0}): 0}
_EPOCH = date(1970, 1, 1).toordinal()
_STATUS_ERRORS = {
    1: (InvalidInputError, "the engine refused the input"),
    2: (InvalidInputError, "the engine refused the settings"),
    3: (InvalidInputError, "the engine refused a sheet format"),
    4: (EngineError, "the engine failed"),
}


def nest(
    parts: Iterable[Part],
    sheets: Sheet | Iterable[Sheet],
    *,
    spacing_mm: float,
    edge_mm: float = 0.0,
    rotations: Iterable[int] = (0, 90, 180, 270),
    remnant_min_mm: float = 0.0,
    sheet_cost_m2: float = 0.0,
    thickness_mm: float | None = None,
    density_g_cm3: float | None = None,
    straighten: bool = True,
    search: bool = True,
    preset: Preset = "fast",
    seed: int = 0,
) -> Result:
    """Nests `parts` on `sheets` and returns the plans.

    - `spacing_mm`: the least distance between two parts.
    - `edge_mm`: the least distance from a part to a sheet edge.
    - `rotations`: the angles a part may turn by: (0, 90, 180, 270), (0, 180) or (0,).
    - `remnant_min_mm`: the shortest free strip at the end of the last sheet that counts as a remnant.
    - `sheet_cost_m2`: the handling cost of one sheet, in m² of material. 0 minimises material alone; a larger
      value favours fewer, larger sheets.
    - `thickness_mm` and `density_g_cm3`: give both to get weights in the plans.
    - `straighten`: with quarter-turn rotations, first turn each part drawn at an odd angle so that its smallest
      bounding rectangle is axis-parallel.
    - `search`: after the first layout, spend a fixed amount of counted work on a better one. False gives the
      first layout alone, and `seed` then changes nothing. `preset` still bounds the no-fit polygons that the
      first layout may build (30,000 for "fast", 210,000 for "balanced", 1,740,000 for "thorough"), so on a
      job that needs more than 30,000 of them the presets can give different layouts without the search.
    - `preset`: how much work the search spends: "fast", "balanced" or "thorough". More work takes longer and
      usually gives a denser layout.
    - `seed`: a whole number from 0 to 2**64 - 1 that picks the search's random stream. Another seed can give
      another layout, so a caller with time to spare can run several seeds and keep the best.

    The same input, preset and seed give the same result on every run. Raises InvalidInputError for an input the
    engine does not accept, and EngineError when the engine cannot be loaded or fails.
    """
    parts = tuple(parts)
    sheets = (sheets,) if isinstance(sheets, Sheet) else tuple(sheets)
    for item in (*parts, *sheets):
        if not isinstance(item, Part | Sheet):
            raise InvalidInputError(f"expected Part and Sheet objects, got {item!r}")
    parts_by_id = _unique(parts, "part")
    sheets_by_id = _unique(sheets, "sheet")
    if not sheets:
        raise InvalidInputError("nest needs at least one sheet")
    rotations = tuple(rotations)
    step = _ROTATION_STEPS.get(frozenset(rotations))
    if step is None:
        raise InvalidInputError(f"rotations must be (0, 90, 180, 270), (0, 180) or (0,), got {rotations!r}")
    if (thickness_mm is None) != (density_g_cm3 is None):
        raise InvalidInputError("give both thickness_mm and density_g_cm3, or neither")
    for name, value in (("straighten", straighten), ("search", search)):
        if not isinstance(value, bool):
            raise InvalidInputError(f"{name} must be True or False")
    if preset not in _PRESETS:
        raise InvalidInputError(f"preset must be 'fast', 'balanced' or 'thorough', got {preset!r}")
    header = struct.pack(
        "<4sIddIddBddBBBQ",
        b"PNC1",
        ABI_VERSION,
        number(spacing_mm, "spacing_mm", 0.0, 1000.0, low_allowed=False),
        number(edge_mm, "edge_mm", 0.0, 1000.0),
        step,
        number(remnant_min_mm, "remnant_min_mm", 0.0, 1e6),
        # The engine needs a thickness even without weights; it only enters the weights.
        1.0 if thickness_mm is None else number(thickness_mm, "thickness_mm", 0.0, 1000.0, low_allowed=False),
        density_g_cm3 is not None,
        0.0 if density_g_cm3 is None else number(density_g_cm3, "density_g_cm3", 0.0, 100.0, low_allowed=False),
        number(sheet_cost_m2, "sheet_cost_m2", 0.0, 1000.0),
        straighten,
        search,
        _PRESETS[preset],
        whole(seed, "seed", U64_MAX),
    )
    text = _compute(header + _pack_sheets(sheets) + _pack_parts(parts))
    return parse_result(text, parts_by_id, sheets_by_id)


def build_info() -> dict:
    """The loaded engine's version, source digest, dependencies, compiler and flags."""
    return json.loads(_library().dunnock_build_info())


def _unique(items: tuple, kind: str) -> dict:
    by_id = {}
    for item in items:
        if item.id in by_id:
            raise InvalidInputError(f"two {kind}s have the id {item.id!r}")
        by_id[item.id] = item
    return by_id


def _text(value: str) -> bytes:
    data = value.encode("utf-8")
    return struct.pack("<I", len(data)) + data


def _ring(points: tuple) -> bytes:
    return struct.pack(f"<I{2 * len(points)}d", len(points), *(c for point in points for c in point))


def _pack_sheets(sheets: tuple[Sheet, ...]) -> bytes:
    out = [struct.pack("<I", len(sheets))]
    for sheet in sheets:
        out += [_text(sheet.id), struct.pack("<ddBq", sheet.length_mm, sheet.width_mm, True, sheet.stock)]
    return b"".join(out)


def _pack_parts(parts: tuple[Part, ...]) -> bytes:
    out = [struct.pack("<I", len(parts))]
    for part in parts:
        planned = part.planned_start
        day = planned.toordinal() - _EPOCH if planned else 0
        out += [_text(part.id), struct.pack("<IBi", part.quantity, planned is not None, day), _ring(part.outline),
                struct.pack("<I", len(part.holes)), *(_ring(hole) for hole in part.holes)]
    return b"".join(out)


def _compute(data: bytes) -> str:
    library = _library()
    result = ctypes.c_void_p()
    status = library.dunnock_compute(data, len(data), ctypes.byref(result))
    if status:
        error, message = _STATUS_ERRORS.get(status, (EngineError, f"the engine returned status {status}"))
        raise error(message)
    try:
        return ctypes.string_at(result.value).decode("utf-8")
    finally:
        library.dunnock_free(result)


@functools.cache
def _library() -> ctypes.CDLL:
    path = _library_path()
    try:
        library = ctypes.CDLL(str(path))
    except OSError as error:
        raise EngineError(f"cannot load the engine library {path}: {error}") from None
    library.dunnock_abi_version.restype = ctypes.c_int32
    library.dunnock_build_info.restype = ctypes.c_char_p
    library.dunnock_compute.restype = ctypes.c_int32
    library.dunnock_compute.argtypes = (ctypes.c_char_p, ctypes.c_int64, ctypes.POINTER(ctypes.c_void_p))
    library.dunnock_free.restype = None
    library.dunnock_free.argtypes = (ctypes.c_void_p,)
    if library.dunnock_abi_version() != ABI_VERSION:
        raise EngineError(f"the engine library {path} has ABI version {library.dunnock_abi_version()}; "
                          f"this package writes version {ABI_VERSION}")
    return library


def _library_path() -> Path:
    """DUNNOCK_LIBRARY if set, else the library shipped in this package."""
    if os.environ.get("DUNNOCK_LIBRARY"):
        return Path(os.environ["DUNNOCK_LIBRARY"])
    here = Path(__file__).resolve().parent
    for name in _LIBRARY_NAMES:
        if (here / name).is_file():
            return here / name
    raise EngineError("no engine library found: install a dunnock wheel that ships one, or set DUNNOCK_LIBRARY "
                      "to the library file")
