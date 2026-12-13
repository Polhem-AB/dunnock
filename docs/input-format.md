# The input buffer (ABI version 6)

`dunnock_compute(const uint8_t* input, int64_t size, char** result)` reads one binary buffer. The Python package writes
it for you (`python/dunnock/_engine.py`); this page is for callers of the C interface.

All numbers are little-endian. `f64` is an IEEE 754 double, `u8`/`u32`/`u64` unsigned and `i32`/`i64` two's
complement integers. There is no padding and no alignment: each field follows the previous one. Text is a `u32`
byte count followed by that many bytes of UTF-8, without a terminating zero. The buffer ends exactly after the
last part; a byte more or less is a malformed input.

## Header and settings

| Offset | Type | Field | Meaning |
| --- | --- | --- | --- |
| 0 | 4 bytes | magic | The ASCII bytes `PNC1` |
| 4 | u32 | version | 6 |
| 8 | f64 | spacing_mm | The least distance between two parts; above 0, at most 1000 |
| 16 | f64 | edge_mm | The least distance from a part to a sheet edge; 0 to 1000 |
| 24 | u32 | rotation_step | 90: turns of 0, 90, 180 and 270°; 180: 0 and 180°; 0: no turns |
| 28 | f64 | remnant_min_mm | The narrowest free strip at the end of the last sheet that counts as a remnant; 0 to 1e6 |
| 36 | f64 | thickness_mm | The material thickness, for the weights; above 0, at most 1000. Give any valid value when there is no density |
| 44 | u8 | has_density | 1 when `density_g_cm3` holds a density, 0 when not (the plans then carry no weights) |
| 45 | f64 | density_g_cm3 | With `has_density` 1: above 0, at most 100 |
| 53 | f64 | sheet_cost_m2 | Each sheet's handling cost in m² of material; 0 to 1000; 0 minimises material alone |
| 61 | u8 | normalise | 1: under rotation step 90, a part drawn at an odd angle is first turned to its smallest bounding rectangle; 0: not. Any other value is malformed |
| 62 | u8 | search | 1: the counted search follows the first layout; 0: the first layout alone. Any other value is malformed |
| 63 | u8 | preset | The search's work: 0 fast, 1 balanced, 2 thorough |
| 64 | u64 | seed | Picks the search's random stream; 0 is the presets' own stream |
| 72 | u32 | format_count | The number of sheet formats that follow |

## Formats

`format_count` times:

| Type | Field | Meaning |
| --- | --- | --- |
| text | id | The format's id, returned in the output |
| f64 | length_mm | The side along x; above 0, at most 1e6 |
| f64 | width_mm | The side along y; above 0, at most 1e6 |
| u8 | has_stock | 1 when `stock_sheets` holds a count |
| i64 | stock_sheets | The sheets in stock. `has_stock` 0 counts as 0 in stock |

The engine uses as many sheets of the formats as the parts need. Stock only decides each plan's `stock_status`
and whether the stock strategy runs.

## Parts

Then a `u32` part count, and that many times:

| Type | Field | Meaning |
| --- | --- | --- |
| text | id | The part's id, returned in the output |
| u32 | count | How many to place |
| u8 | has_planned | 1 when `planned_day` holds a date |
| i32 | planned_day | The planned start, in days since 1970-01-01; orders the `planned_start_order` strategy |
| u32 | point_count | The number of points of the outline |
| f64 pairs | points | `point_count` times (x_mm, y_mm) |
| u32 | hole_count | The number of holes |
| rings | holes | `hole_count` times: a `u32` point count and that many (x_mm, y_mm) pairs |

The outline and the holes are in the same coordinates, open or closed, in either orientation. A part whose
outline is not a simple polygon (after merging consecutive equal points), or that has a coordinate beyond 1e6 mm,
does not fit: it is reported in `not_fitted`, not refused. A hole that is not usable (not simple, not inside the outline, or overlapping an earlier hole) is ignored, and
the part is solid there. See [engine.md](engine.md) for how parts are cleaned and placed.

## Status codes

`dunnock_compute` returns one of the codes in `include/dunnock.h`. Only status 0 sets `*result`, to a text
that the caller frees with `dunnock_free`.

| Code | Name | When |
| --- | --- | --- |
| 0 | `DUNNOCK_OK` | The result is in `*result` |
| 1 | `DUNNOCK_INPUT_MALFORMED` | Not a complete version-6 buffer; a switch byte other than 0 or 1; an id that is not well-formed UTF-8; the thickness or the density out of bounds |
| 2 | `DUNNOCK_SETTINGS_INVALID` | Spacing, edge distance, rotation step, minimum remnant or sheet cost out of bounds, or a preset other than 0, 1 or 2 |
| 3 | `DUNNOCK_FORMAT_INVALID` | A format side not above 0 or above 1e6 |
| 4 | `DUNNOCK_INTERNAL_ERROR` | Anything else, for example out of memory |

A value that is not a number (NaN) is out of bounds wherever a bound applies.

## Versions

The version field changes with every change to the layout, and the engine reads one version only. Version 6 is
the first public one. `dunnock_abi_version()` returns the version a library reads.
