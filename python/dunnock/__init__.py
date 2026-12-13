"""Dunnock: deterministic nesting of parts on sheets, for sheet metal and other flat stock.

    import dunnock

    bracket = dunnock.Part("bracket", [(0, 0), (400, 0), (400, 100), (100, 100), (100, 400), (0, 400)], quantity=60)
    result = dunnock.nest([bracket], dunnock.Sheet(2500, 1250), spacing_mm=5, edge_mm=5)
    for layout in result.highest_utilisation.sheets:
        for placement in layout.placements:
            print(placement.part_id, placement.x_mm, placement.y_mm, placement.rotation_deg)

All lengths are in millimetres.
"""

from ._engine import Preset, build_info, nest
from ._errors import DunnockError, EngineError, InvalidInputError
from ._inputs import Part, Point, Sheet
from ._results import Placement, Plan, Remnant, Result, SheetLayout, StockStatus

__version__ = "2.0.0"

__all__ = [
    "DunnockError",
    "EngineError",
    "InvalidInputError",
    "Part",
    "Placement",
    "Plan",
    "Point",
    "Preset",
    "Remnant",
    "Result",
    "Sheet",
    "SheetLayout",
    "StockStatus",
    "build_info",
    "nest",
]
