from __future__ import annotations

import math
from collections.abc import Iterable
from dataclasses import dataclass
from datetime import date

from ._errors import InvalidInputError

Point = tuple[float, float]

#: The engine's bounds: a sheet side in mm, and the input layout's integer fields.
MAX_SIDE_MM = 1e6
U32_MAX = 2**32 - 1
I64_MAX = 2**63 - 1
U64_MAX = 2**64 - 1


@dataclass(frozen=True)
class Part:
    """A part to cut: its outline and holes in mm, and how many to place.

    The outline and each hole are simple polygons, open or closed, in any orientation and any coordinates. Holes
    are in the outline's coordinates, and a smaller part may be placed inside one. A part that fits on no sheet,
    or whose outline is not a simple polygon, is reported as unplaced, not as an error. A hole that is not usable
    is ignored: the part is solid there.

    `planned_start` orders the parts of the `planned_start_order` plan: earliest first, parts without a date last.
    """

    id: str
    outline: tuple[Point, ...]
    quantity: int = 1
    holes: tuple[tuple[Point, ...], ...] = ()
    planned_start: date | None = None

    def __post_init__(self) -> None:
        _check_id(self.id, "part")
        object.__setattr__(self, "outline", _ring(self.outline, f"part {self.id!r} outline"))
        object.__setattr__(self, "holes", tuple(_ring(hole, f"part {self.id!r} hole") for hole in self.holes))
        object.__setattr__(self, "quantity", whole(self.quantity, f"part {self.id!r} quantity", U32_MAX))
        if self.planned_start is not None and not isinstance(self.planned_start, date):
            raise InvalidInputError(f"part {self.id!r} planned_start must be a datetime.date or None")


@dataclass(frozen=True)
class Sheet:
    """A sheet format: its length along x and width along y in mm, and the sheets of it in stock.

    The engine uses as many sheets as the parts need. `stock` only decides each plan's `stock_status` and whether
    the `stock` plan is computed. `id` defaults to the size, for example "2500x1250".
    """

    length_mm: float
    width_mm: float
    stock: int = 0
    id: str = ""

    def __post_init__(self) -> None:
        length = number(self.length_mm, "sheet length_mm", 0.0, MAX_SIDE_MM, low_allowed=False)
        width = number(self.width_mm, "sheet width_mm", 0.0, MAX_SIDE_MM, low_allowed=False)
        object.__setattr__(self, "length_mm", length)
        object.__setattr__(self, "width_mm", width)
        object.__setattr__(self, "stock", whole(self.stock, "sheet stock", I64_MAX))
        if self.id == "":
            object.__setattr__(self, "id", f"{length:g}x{width:g}")
        _check_id(self.id, "sheet")


def number(value: object, name: str, low: float, high: float, *, low_allowed: bool = True) -> float:
    """`value` as a float in [low, high], or (low, high] when `low_allowed` is false."""
    if isinstance(value, bool) or not isinstance(value, int | float) or not math.isfinite(value):
        raise InvalidInputError(f"{name} must be a finite number")
    if not (low <= value <= high) or (value == low and not low_allowed):
        bound = "[" if low_allowed else "("
        raise InvalidInputError(f"{name} must be in {bound}{low:g}, {high:g}], got {value!r}")
    return float(value)


def whole(value: object, name: str, high: int) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= high:
        raise InvalidInputError(f"{name} must be a whole number from 0 to {high}, got {value!r}")
    return value


def _check_id(value: object, kind: str) -> None:
    if not isinstance(value, str) or not value:
        raise InvalidInputError(f"a {kind} id must be a non-empty string, got {value!r}")
    try:
        value.encode("utf-8")
    except UnicodeEncodeError:
        raise InvalidInputError(f"{kind} id {value!r} is not valid UTF-8") from None


def _ring(points: Iterable[Iterable[float]], name: str) -> tuple[Point, ...]:
    ring = []
    for point in points:
        try:
            x, y = point
        except (TypeError, ValueError):
            raise InvalidInputError(f"{name}: each point must be an (x, y) pair, got {point!r}") from None
        ring.append((number(x, f"{name} x", -math.inf, math.inf), number(y, f"{name} y", -math.inf, math.inf)))
    return tuple(ring)
