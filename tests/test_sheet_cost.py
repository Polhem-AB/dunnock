"""The format objective (docs/engine.md): `sheet_cost_m2`, each sheet's handling cost in m² of material. Each new
sheet takes the format with the most part area per (sheet area + cost); 0, the default, is material alone."""

from __future__ import annotations

import math

import pytest

import dunnock

SQUARE = ((0.0, 0.0), (300.0, 0.0), (300.0, 300.0), (0.0, 300.0))
#: A small format that holds two squares at 90.7 % and a large one that holds 18 at 81 %.
SHEETS = (dunnock.Sheet(620.0, 320.0, id="small"), dunnock.Sheet(2000.0, 1000.0, id="large"))


def sheet_ids(**cost) -> list[str]:
    result = dunnock.nest([dunnock.Part("sq", SQUARE, 40)], SHEETS, spacing_mm=5.0, edge_mm=5.0,
                          remnant_min_mm=300.0, **cost)
    return [layout.sheet.id for layout in result.highest_utilisation.sheets]


def test_material_alone_takes_the_fuller_small_sheets_and_a_cost_the_large_ones():
    # 0: 20 small sheets (3.97 m²). 1 m² per sheet: two large sheets of 18, then the last 4 on two small ones.
    assert sheet_ids() == sheet_ids(sheet_cost_m2=0.0) == ["small"] * 20
    assert sheet_ids(sheet_cost_m2=1.0) == ["large", "large", "small", "small"]


@pytest.mark.parametrize("cost", [-0.25, 1000.5, math.nan, math.inf, True, "1"])
def test_a_cost_out_of_range_is_refused(cost):
    with pytest.raises(dunnock.InvalidInputError, match="sheet_cost_m2"):
        sheet_ids(sheet_cost_m2=cost)
