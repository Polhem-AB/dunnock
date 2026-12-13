from __future__ import annotations

import json
import math
from dataclasses import dataclass
from typing import Literal

from ._inputs import Part, Point, Sheet

StockStatus = Literal["stock_suffices", "must_order", "parts_do_not_fit"]

# Exact quarter turns, so a quarter-turned part keeps exact coordinates.
_QUARTER_TURNS = {0: (1.0, 0.0), 90: (0.0, 1.0), 180: (-1.0, 0.0), 270: (0.0, -1.0)}


@dataclass(frozen=True)
class Placement:
    """One part on a sheet: turned `rotation_deg` counter-clockwise about the origin, then moved so the minimum of
    its bounding box lies at (`x_mm`, `y_mm`). `outline` and `holes` give the placed geometry."""

    part: Part
    x_mm: float
    y_mm: float
    rotation_deg: float

    def __repr__(self) -> str:
        return (f"Placement(part_id={self.part_id!r}, x_mm={self.x_mm!r}, y_mm={self.y_mm!r}, "
                f"rotation_deg={self.rotation_deg!r})")

    @property
    def part_id(self) -> str:
        return self.part.id

    @property
    def outline(self) -> tuple[Point, ...]:
        return self._place(self.part.outline)

    @property
    def holes(self) -> tuple[tuple[Point, ...], ...]:
        return tuple(self._place(hole) for hole in self.part.holes)

    def _place(self, ring: tuple[Point, ...]) -> tuple[Point, ...]:
        if self.rotation_deg % 90 == 0:
            cos, sin = _QUARTER_TURNS[int(self.rotation_deg) % 360]
        else:
            angle = math.radians(self.rotation_deg)
            cos, sin = math.cos(angle), math.sin(angle)
        turned = [(x * cos - y * sin, x * sin + y * cos) for x, y in self.part.outline]
        dx = self.x_mm - min(x for x, _ in turned)
        dy = self.y_mm - min(y for _, y in turned)
        return tuple((x * cos - y * sin + dx, x * sin + y * cos + dy) for x, y in ring)


@dataclass(frozen=True)
class SheetLayout:
    """One cut sheet: its format, the parts placed on it, and placed part area over sheet area."""

    sheet: Sheet
    placements: tuple[Placement, ...]
    utilisation: float


@dataclass(frozen=True)
class Remnant:
    """The free strip at the right end of a plan's last sheet, at least the `remnant_min_mm` setting long."""

    length_mm: float
    width_mm: float
    kg: float | None


@dataclass(frozen=True)
class Plan:
    """One way to cut the job.

    `utilisation` is part area over the area of the sheets used, less the remnant. The weights are None unless
    `nest` got a thickness and a density. `unplaced` maps the id of each part that fits on no sheet to the number
    of copies left over.
    """

    strategy: str
    sheets: tuple[SheetLayout, ...]
    utilisation: float
    sheet_kg: float | None
    waste_kg: float | None
    remnant: Remnant | None
    unplaced: dict[str, int]
    stock_status: StockStatus


@dataclass(frozen=True)
class Result:
    """The plans for one job.

    `highest_utilisation` uses the least material. `planned_start_order` places the parts in planned-start order, so
    the earliest parts are on the first sheets. `stock` is computed only when `highest_utilisation` needs more
    sheets of a format than its stock and some format has stock; it then uses stocked formats first.
    `engine_output` is the engine's JSON text: the same input always gives the same text.
    """

    highest_utilisation: Plan
    planned_start_order: Plan
    stock: Plan | None
    engine_output: str

    @property
    def plans(self) -> tuple[Plan, ...]:
        return tuple(plan for plan in (self.highest_utilisation, self.planned_start_order, self.stock) if plan)


def parse_result(text: str, parts: dict[str, Part], sheets: dict[str, Sheet]) -> Result:
    plans = {data["strategy"]: _plan(data, parts, sheets) for data in json.loads(text)}
    return Result(plans["highest_utilisation"], plans["planned_start_order"], plans.get("stock"), text)


def _plan(data: dict, parts: dict[str, Part], sheets: dict[str, Sheet]) -> Plan:
    layouts = tuple(
        SheetLayout(
            sheets[sheet["format_id"]],
            tuple(Placement(parts[p["part_id"]], p["x_mm"], p["y_mm"], p["rotation_deg"])
                  for p in sheet["placements"]),
            sheet["utilisation"],
        )
        for sheet in data["sheets"]
    )
    remnant = data["remnant"] and Remnant(**data["remnant"])
    unplaced = {item["part_id"]: item["count"] for item in data["not_fitted"]}
    return Plan(data["strategy"], layouts, data["utilisation"], data["sheet_kg"], data["waste_kg"], remnant,
                unplaced, data["stock_status"])
