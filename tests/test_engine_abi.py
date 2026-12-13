"""The C interface: the version-6 input buffer of docs/input-format.md, the status codes, the output's keys and the
build information. These tests write buffers themselves and call dunnock_compute directly."""

from __future__ import annotations

import ctypes
import json
import math
import struct
from datetime import date

import pytest

import dunnock
from dunnock import _engine

SQUARE = ((0.0, 0.0), (100.0, 0.0), (100.0, 100.0), (0.0, 100.0))
HOLE = ((20.0, 20.0), (80.0, 20.0), (80.0, 80.0), (20.0, 80.0))
#: Byte offsets in the buffer (docs/input-format.md).
SPACING, SHEET_COST, NORMALISE, SEARCH, PRESET, SEED, FORMATS = 8, 53, 61, 62, 63, 64, 72


def pack(*, spacing=5.0, edge=5.0, rotation_step=90, remnant=300.0, thickness=2.0, density=None, sheet_cost=0.0,
         normalise=1, search=1, preset=0, seed=0, formats=(("f", 2500.0, 1250.0, None),), parts=()) -> bytes:
    """A version-6 buffer written from the documented layout. A format is (id, length, width, stock or None); a
    part is (id, count, planned day or None, points, holes)."""
    def text(value: str) -> bytes:
        data = value.encode("utf-8")
        return struct.pack("<I", len(data)) + data

    def ring(points) -> bytes:
        return struct.pack("<I", len(points)) + b"".join(struct.pack("<dd", x, y) for x, y in points)

    out = [b"PNC1", struct.pack("<IddIddBddBBBQ", 6, spacing, edge, rotation_step, remnant, thickness,
                                density is not None, density or 0.0, sheet_cost, normalise, search, preset, seed)]
    out.append(struct.pack("<I", len(formats)))
    for format_id, length, width, stock in formats:
        out += [text(format_id), struct.pack("<ddBq", length, width, stock is not None, stock or 0)]
    out.append(struct.pack("<I", len(parts)))
    for part_id, count, day, points, holes in parts:
        out += [text(part_id), struct.pack("<IBi", count, day is not None, day or 0), ring(points),
                struct.pack("<I", len(holes)), *(ring(hole) for hole in holes)]
    return b"".join(out)


def compute(data: bytes) -> tuple[int, bytes | None]:
    library = _engine._library()
    result = ctypes.c_void_p()
    status = library.dunnock_compute(data, len(data), ctypes.byref(result))
    if not result.value:
        return status, None
    try:
        return status, ctypes.string_at(result.value)
    finally:
        library.dunnock_free(result)


class Written(Exception):
    pass


def keep(data: bytes):
    raise Written(data)


def test_dunnock_writes_the_documented_layout(monkeypatch):
    monkeypatch.setattr(_engine, "_compute", keep)
    with pytest.raises(Written) as written:
        dunnock.nest([dunnock.Part("p", SQUARE, 3, [HOLE], date(2027, 1, 2))],
                     [dunnock.Sheet(1000, 500, 2, "s")], spacing_mm=2.5, edge_mm=1, rotations=(0, 180),
                     remnant_min_mm=40, sheet_cost_m2=0.5, thickness_mm=3, density_g_cm3=7.85, straighten=False,
                     preset="balanced", seed=2**64 - 1)
    day = (date(2027, 1, 2) - date(1970, 1, 1)).days
    assert written.value.args[0] == pack(
        spacing=2.5, edge=1.0, rotation_step=180, remnant=40.0, thickness=3.0, density=7.85, sheet_cost=0.5,
        normalise=0, preset=1, seed=2**64 - 1, formats=(("s", 1000.0, 500.0, 2),),
        parts=(("p", 3, day, SQUARE, (HOLE,)),))


def test_a_well_formed_input_is_computed():
    status, text = compute(pack(parts=(("p", 2, None, SQUARE, (HOLE,)),)))
    assert status == 0
    plans = json.loads(text)
    assert [plan["strategy"] for plan in plans] == ["highest_utilisation", "planned_start_order"]


@pytest.mark.parametrize("data", [
    b"",
    b"XXXX",
    b"PNC1\x01\x00\x00\x00",
    pack()[:-1],
    pack() + b"\x00",
], ids=["empty", "magic", "version 1", "cut", "trailing byte"])
def test_a_malformed_buffer_is_status_1(data):
    assert compute(data) == (1, None)


def test_a_version_5_buffer_is_refused():
    """Version 5 has neither the preset nor the seed."""
    data = bytearray(pack())
    data[4:8] = struct.pack("<I", 5)
    del data[PRESET:FORMATS]
    assert compute(bytes(data))[0] == 1


@pytest.mark.parametrize("at", [NORMALISE, SEARCH])
def test_a_switch_byte_that_is_not_0_or_1_is_status_1(at):
    data = bytearray(pack())
    data[at] = 2
    assert compute(bytes(data))[0] == 1


@pytest.mark.parametrize("preset", [0, 1, 2])
def test_each_preset_is_accepted(preset):
    assert compute(pack(preset=preset, search=0, parts=(("p", 1, None, SQUARE, ()),)))[0] == 0


@pytest.mark.parametrize("preset", [3, 255])
def test_an_unknown_preset_is_status_2(preset):
    assert compute(pack(preset=preset))[0] == 2


@pytest.mark.parametrize("settings", [
    {"spacing": 0.0}, {"spacing": -1.0}, {"spacing": 1000.5}, {"spacing": math.nan},
    {"edge": -1.0}, {"edge": 1000.5}, {"rotation_step": 45}, {"remnant": -1.0}, {"remnant": 1e6 + 1},
    {"sheet_cost": -0.25}, {"sheet_cost": 1000.5}, {"sheet_cost": math.nan},
])
def test_settings_out_of_bounds_are_status_2(settings):
    assert compute(pack(**settings))[0] == 2


@pytest.mark.parametrize("sheet", [("f", 0.0, 1250.0, None), ("f", math.inf, 1250.0, None), ("f", 1e6 + 1, 1250.0, None)])
def test_a_format_without_area_or_out_of_bounds_is_status_3(sheet):
    assert compute(pack(formats=(sheet,)))[0] == 3


@pytest.mark.parametrize("settings", [{"thickness": 0.0}, {"thickness": 1000.5}, {"density": 0.0},
                                      {"density": 100.5}])
def test_a_thickness_or_density_out_of_bounds_is_status_1(settings):
    assert compute(pack(**settings))[0] == 1


@pytest.mark.parametrize("raw", [b"\xff", b"\xc0\xaf", b"\xed\xa0\x80", b"\xf4\x90\x80\x80", b"\xe2\x82"])
def test_an_id_that_is_not_utf8_is_status_1(raw):
    good = pack()
    bad = good.replace(b"\x01\x00\x00\x00f", struct.pack("<I", len(raw)) + raw)
    assert bad != good and compute(bad)[0] == 1


def test_holes_follow_the_points_and_a_cut_buffer_is_refused():
    plain = pack(parts=(("p", 1, None, SQUARE, ()),))
    holed = pack(parts=(("p", 1, None, SQUARE, (HOLE,)),))
    assert holed == plain[:-4] + struct.pack("<II", 1, 4) + b"".join(struct.pack("<dd", x, y) for x, y in HOLE)
    assert compute(plain)[0] == 0 and compute(holed)[0] == 0
    assert compute(holed[:-16])[0] == 1  # the hole names four points and holds three
    assert compute(plain[:-4])[0] == 1  # no hole count
    assert compute(plain[:-4] + struct.pack("<I", 2**32 - 1))[0] == 1  # more holes than the buffer holds


def test_the_output_has_the_documented_keys():
    status, text = compute(pack(density=7.85, formats=(("f", 1000.0, 500.0, 1),),
                                parts=(("p", 2, 20000, SQUARE, ()), ("big", 1, None, ((0, 0), (2000, 0), (2000, 10)), ()))))
    assert status == 0
    for plan in json.loads(text):
        assert set(plan) == {"strategy", "sheets", "utilisation", "sheet_kg", "waste_kg", "remnant", "part_sheets",
                             "not_fitted", "stock_status"}
        for sheet in plan["sheets"]:
            assert set(sheet) == {"format_id", "length_mm", "width_mm", "placements", "utilisation"}
            assert isinstance(sheet["length_mm"], float)
            for placement in sheet["placements"]:
                assert set(placement) == {"part_id", "x_mm", "y_mm", "rotation_deg"}
        assert plan["not_fitted"] == [{"part_id": "big", "count": 1}]
        assert plan["part_sheets"] == {"p": [1]}


def test_unicode_ids_round_trip():
    part = dunnock.Part('p "ä" \\ ✓', SQUARE, 1)
    layout = dunnock.nest([part], dunnock.Sheet(2500, 1250, 1, "vä"), spacing_mm=5).highest_utilisation.sheets[0]
    assert layout.placements[0].part_id == part.id and layout.sheet.id == "vä"


def test_the_build_information():
    info = dunnock.build_info()
    assert set(info) == {"version", "source_sha256", "dependencies", "compiler", "flags", "presets"}
    assert info["version"] == dunnock.__version__
    assert info["presets"] == "fast,balanced,thorough"
    assert "-ffp-contract=off" in info["flags"] and "-march" not in info["flags"]
    assert info["dependencies"] == "clipper2=Clipper2_2.0.1@21ebba05db8894f0c7217ad35ea518080f324946"
    assert len(info["source_sha256"]) == 64 and int(info["source_sha256"], 16) >= 0
