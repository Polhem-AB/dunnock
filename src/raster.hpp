// raster.hpp: the cells of a sheet that a placed part's solid covers entirely, and the "fits nowhere" test of a
// (part, turn) against them (1.8.0). Internal to the engine.
//
// A sheet is cut into square cells of side `cell` from the origin `origin` (both axes). A cell is blocked when it
// lies, closed, in the interior of a placed part's solid (the inflated envelope minus the boxes of its shrunk
// holes). A free position of a moving part has no interior point in common with any solid, so every cell that lies
// inside the moving part's inflated envelope there is not blocked. The pattern of a turn lists cells, relative to
// the cell that holds the part's position, that lie inside its inflated envelope wherever in that cell the
// position is: a turn whose pattern meets a blocked cell at every position of the sheet fits nowhere. Every test
// is in integers (rounded towards the inside), so the answer "fits nowhere" is the exact one.
#pragma once

#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

#include "nest_types.hpp"

namespace pnc {

// Cells [a0, a1] of row b: an interval of cells.
struct CellRun {
  i64 b, a0, a1;
};

// The scratch of inside_cells, kept by its caller between calls (the engine keeps one per calculation). A call
// clears every line it uses first, so what an earlier call left there changes nothing. Until 2.0.0 these were
// thread_local: their destructors ran at process exit on the main thread, after the C++ runtime linked into the
// Windows library was gone, and the process ended with an access violation (0xC0000005).
struct RasterScratch {
  struct Crossing {
    i64 lo, hi;
    int dir;
    bool operator<(const Crossing& o) const { return std::tie(lo, hi, dir) < std::tie(o.lo, o.hi, o.dir); }
  };
  std::vector<std::vector<Crossing>> on_line;
  std::vector<std::vector<std::pair<i64, i64>>> touched, inside;
};

// The cells of the grid (origin, cell) that lie, closed, in the interior of `rings` (non-zero winding) moved by
// (dx, dy), outside the boxes `minus` (moved too), as runs per row, in increasing row order.
void inside_cells(const Paths64& rings, const std::vector<Box>& minus, i64 dx, i64 dy, i64 origin, i64 cell,
                  std::vector<CellRun>& out, RasterScratch& scratch);

// A turn's pattern: up to PATTERN_ROWS rows of cells relative to the position's cell, the longest first and each
// next one as far from the rows before it as possible. Each run's cells lie inside the inflated envelope at every
// position inside that cell.
std::vector<CellRun> pattern_of(const Paths64& inflated, i64 cell, RasterScratch& scratch);

// Whether a position's cell (i, j) is in a feasibility map, and whether any cell of the box [i0, i1] x [j0, j1] is.
bool in_map(const std::vector<CellRun>& map, i64 i, i64 j);
bool any_in_map(const std::vector<CellRun>& map, i64 i0, i64 i1, i64 j0, i64 j1);

// The free cells of one sheet, as runs per row.
class SheetRaster {
 public:
  SheetRaster() = default;
  SheetRaster(i64 origin, i64 cell, i64 length, i64 width, i64 margin);
  bool made() const { return nx_ > 0; }
  // Blocks the cells of `runs` (sheet rows and columns).
  void block(const std::vector<CellRun>& runs);
  // The cells (i, j) of positions x in [x0, x1], y in [y0, y1] (cell i holds x) at which every cell of `pattern`
  // is free, into `map` as runs per row (row j, cells [a0, a1]); empty when none.
  void feasible(const std::vector<CellRun>& pattern, i64 x0, i64 x1, i64 y0, i64 y1, std::vector<CellRun>& map) const;
  i64 cell_of(i64 x) const;

 private:
  i64 origin_ = 0, cell_ = 1, nx_ = 0, ny_ = 0;
  std::vector<std::vector<std::pair<i64, i64>>> free_;  // per row, its free cells as sorted runs
  std::vector<i64> longest_;                             // per row, its longest run (the open ends counted)
  mutable std::vector<std::pair<i64, i64>> at_, next_;   // scratch of feasible()
 public:
  mutable uint64_t steps = 0;  // counted work of feasible(): the free runs long enough for a run of the pattern
 private:
};

}  // namespace pnc
