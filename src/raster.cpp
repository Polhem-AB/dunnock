// The cells covered by placed parts and the "fits nowhere" test: see raster.hpp.

#include "raster.hpp"

#include <algorithm>
#include <tuple>

namespace pnc {

namespace {

constexpr i64 FAR = i64{1} << 60;  // beyond every cell index: an open end of a row

i64 floor_div(i128 a, i128 b) {  // b > 0
  i128 q = a / b;
  if (q * b > a) --q;
  return static_cast<i64>(q);
}
i64 ceil_div(i128 a, i128 b) { return -floor_div(-a, b); }

// Where the edge p-q (p.y != q.y) meets the line y = Y (between their y), rounded down and up: p.x plus
// (Y - p.y) (q.x - p.x) / (q.y - p.y), in 64 bits when the product fits, else in 128.
std::pair<i64, i64> x_at(const Point64& p, const Point64& q, i64 Y) {
  i64 den = q.y - p.y, num;
  if (__builtin_mul_overflow(Y - p.y, q.x - p.x, &num)) {
    i128 wide = static_cast<i128>(Y - p.y) * (q.x - p.x), d = den;
    if (d < 0) wide = -wide, d = -d;
    return {p.x + floor_div(wide, d), p.x + ceil_div(wide, d)};
  }
  if (den < 0) num = -num, den = -den;
  i64 f = num / den;
  if (f * den > num) --f;
  const i64 c = f * den == num ? f : f + 1;
  return {p.x + f, p.x + c};
}

using Intervals = std::vector<std::pair<i64, i64>>;  // closed, sorted, apart

Intervals intersect(const Intervals& a, const Intervals& b) {
  Intervals out;
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    const i64 lo = std::max(a[i].first, b[j].first), hi = std::min(a[i].second, b[j].second);
    if (lo <= hi) out.emplace_back(lo, hi);
    if (a[i].second < b[j].second) ++i; else ++j;
  }
  return out;
}

// `a` minus the closed ranges `cut` (sorted by start), as integers.
Intervals subtract(const Intervals& a, Intervals& cut) {
  std::sort(cut.begin(), cut.end());
  Intervals out;
  size_t j = 0;
  for (auto [lo, hi] : a) {
    while (j < cut.size() && cut[j].second < lo) ++j;
    for (size_t k = j; k < cut.size() && cut[k].first <= hi && lo <= hi; ++k) {
      if (cut[k].first > lo) out.emplace_back(lo, cut[k].first - 1);
      lo = std::max(lo, cut[k].second + 1);
    }
    if (lo <= hi) out.emplace_back(lo, hi);
  }
  return out;
}

}  // namespace

// Per grid line, the open intervals inside the rings (non-zero) from the edges that cross it (an edge counts for
// lines y with min y <= Y < max y), each rounded inwards to integers (start rounded down plus one, end rounded up
// minus one): the interior on that line wherever no edge touches it. Per row (between two lines), their
// intersection minus the x range of every edge that touches the closed row, and minus the boxes: what is left has
// both lines and every vertical segment between them in the interior, so a cell inside it lies in the interior.
// Crossings in the same 1 µm step may be sorted in any order: the intervals they make there round to nothing.
void inside_cells(const Paths64& rings, const std::vector<Box>& minus, i64 dx, i64 dy, i64 origin, i64 cell,
                  std::vector<CellRun>& out, RasterScratch& scratch) {
  out.clear();
  i64 ymin = FAR, ymax = -FAR;
  for (const auto& ring : rings) {
    for (const auto& v : ring) ymin = std::min(ymin, v.y + dy), ymax = std::max(ymax, v.y + dy);
  }
  if (ymin > ymax) return;
  const i64 k0 = ceil_div(ymin - origin, cell), k1 = floor_div(ymax - origin, cell);
  if (k1 - k0 < 1) return;
  const size_t lines = static_cast<size_t>(k1 - k0 + 1);
  using Crossing = RasterScratch::Crossing;
  // Scratch kept between calls (raster.hpp); each line below `lines` is cleared before use.
  std::vector<std::vector<Crossing>>& on_line = scratch.on_line;
  std::vector<Intervals>& touched = scratch.touched;
  std::vector<Intervals>& inside = scratch.inside;
  if (on_line.size() < lines) on_line.resize(lines), touched.resize(lines), inside.resize(lines);
  for (size_t k = 0; k < lines; ++k) on_line[k].clear(), touched[k].clear(), inside[k].clear();
  for (const auto& ring : rings) {
    const size_t n = ring.size();
    for (size_t i = 0; i < n; ++i) {
      const Point64 p{ring[i].x + dx, ring[i].y + dy}, q{ring[(i + 1) % n].x + dx, ring[(i + 1) % n].y + dy};
      const i64 lo = std::min(p.y, q.y), hi = std::max(p.y, q.y);
      if (p.y != q.y) {
        const i64 first = std::max(k0, ceil_div(lo - origin, cell)), last = std::min(k1, ceil_div(hi - origin, cell) - 1);
        for (i64 k = first; k <= last; ++k) {
          const auto [fx, cx] = x_at(p, q, origin + k * cell);
          on_line[static_cast<size_t>(k - k0)].push_back({fx, cx, q.y > p.y ? 1 : -1});
        }
      }
      // Rows whose closed band the edge touches, with the edge's x range inside the band.
      const i64 b0 = std::max(k0, ceil_div(lo - origin, cell) - 1), b1 = std::min(k1 - 1, floor_div(hi - origin, cell));
      for (i64 b = b0; b <= b1; ++b) {
        i64 xl, xh;
        if (p.y == q.y) {
          xl = std::min(p.x, q.x), xh = std::max(p.x, q.x);
        } else {
          const i64 ya = std::max(lo, origin + b * cell), yb = std::min(hi, origin + (b + 1) * cell);
          const auto a = x_at(p, q, ya), c = x_at(p, q, yb);
          xl = std::min(a.first, c.first), xh = std::max(a.second, c.second);
        }
        touched[static_cast<size_t>(b - k0)].emplace_back(xl, xh);
      }
    }
  }
  for (size_t k = 0; k < lines; ++k) {
    auto& list = on_line[k];
    std::sort(list.begin(), list.end());
    int winding = 0;
    i64 start = 0;
    for (const Crossing& c : list) {
      const int was = winding;
      winding += c.dir;
      if (was == 0 && winding != 0) start = c.lo + 1;
      if (was != 0 && winding == 0 && start <= c.hi - 1) inside[k].emplace_back(start, c.hi - 1);
    }
  }
  for (i64 b = k0; b < k1; ++b) {
    const size_t r = static_cast<size_t>(b - k0);
    Intervals row = intersect(inside[r], inside[r + 1]);
    if (row.empty()) continue;
    Intervals& cut = touched[r];
    const i64 y0 = origin + b * cell, y1 = y0 + cell;
    for (const Box& m : minus) {
      if (m.y0 + dy <= y1 && m.y1 + dy >= y0) cut.emplace_back(m.x0 + dx, m.x1 + dx);
    }
    for (const auto& [l, h] : subtract(row, cut)) {
      const i64 a0 = ceil_div(l - origin, cell), a1 = floor_div(h - origin, cell) - 1;
      if (a0 <= a1) out.push_back({b, a0, a1});
    }
  }
}

// A cell a of row b (relative to the position's cell, in the turn's frame with the grid at 0) is in the pattern
// when the 2 x 2 cells a - 1 .. a by b - 1 .. b lie inside the envelope: at position t, sheet cell (i + a, j + b)
// is t's offset within its own cell (0 to cell) before that square's far corner, so inside it. Per row the
// longest run is kept; of those, the PATTERN_ROWS longest (ties: the lower row).
std::vector<CellRun> pattern_of(const Paths64& inflated, i64 cell, RasterScratch& scratch) {
  std::vector<CellRun> cells;
  inside_cells(inflated, {}, 0, 0, 0, cell, cells, scratch);
  std::vector<CellRun> rows;
  size_t i = 0;
  Intervals below;
  i64 below_b = -FAR;
  while (i < cells.size()) {
    const i64 b = cells[i].b;
    Intervals here;
    for (; i < cells.size() && cells[i].b == b; ++i) here.emplace_back(cells[i].a0, cells[i].a1);
    if (below_b == b - 1) {
      CellRun best{b, 0, -1};
      for (const auto& [p, q] : intersect(below, here)) {
        if (q - (p + 1) > best.a1 - best.a0) best = {b, p + 1, q};
      }
      if (best.a0 <= best.a1) rows.push_back(best);
    }
    below = std::move(here);
    below_b = b;
  }
  // The longest first (ties: the lower row), then each time the row farthest from those taken (ties: the longer,
  // then the lower): rows next to each other ask nearly the same.
  std::vector<CellRun> order;
  std::vector<char> taken(rows.size(), 0);
  while (order.size() < rows.size() && order.size() < PATTERN_ROWS) {
    size_t best = rows.size();
    i64 best_gap = -1;
    for (size_t k = 0; k < rows.size(); ++k) {
      if (taken[k]) continue;
      i64 gap = FAR;
      for (const CellRun& o : order) gap = std::min(gap, o.b < rows[k].b ? rows[k].b - o.b : o.b - rows[k].b);
      if (best == rows.size() || gap > best_gap ||
          (gap == best_gap && rows[k].a1 - rows[k].a0 > rows[best].a1 - rows[best].a0)) {
        best = k;
        best_gap = gap;
      }
    }
    taken[best] = 1;
    order.push_back(rows[best]);
  }
  return order;
}

SheetRaster::SheetRaster(i64 origin, i64 cell, i64 length, i64 width, i64 margin)
    : origin_(origin), cell_(cell) {
  nx_ = ceil_div(length + margin - origin, cell) + 1;
  ny_ = ceil_div(width + margin - origin, cell) + 1;
  free_.assign(static_cast<size_t>(ny_), {{-FAR, FAR}});
  longest_.assign(static_cast<size_t>(ny_), FAR);
}

// Cells outside the grid are never blocked (the open ends), so a row's first and last run reach beyond it.
void SheetRaster::block(const std::vector<CellRun>& runs) {
  for (const CellRun& run : runs) {
    if (run.b < 0 || run.b >= ny_) continue;
    auto& row = free_[static_cast<size_t>(run.b)];
    // The runs that meet [a0, a1]: cut out, keeping what lies on either side.
    auto first = std::lower_bound(row.begin(), row.end(), run.a0,
                                  [](const std::pair<i64, i64>& r, i64 v) { return r.second < v; });
    auto last = first;
    while (last != row.end() && last->first <= run.a1) ++last;
    if (first == last) continue;
    const std::pair<i64, i64> left{first->first, run.a0 - 1}, right{run.a1 + 1, (last - 1)->second};
    i64 lost = 0;
    for (auto it = first; it != last; ++it) lost = std::max(lost, it->second - it->first + 1);
    std::pair<i64, i64> keep[2];
    int n = 0;
    if (left.first <= left.second) keep[n++] = left;
    if (right.first <= right.second) keep[n++] = right;
    const auto at = row.erase(first, last);
    row.insert(at, keep, keep + n);
    i64& longest = longest_[static_cast<size_t>(run.b)];
    if (lost >= longest) {  // the longest run may have been cut: count again
      longest = 0;
      for (const auto& [lo, hi] : row) longest = std::max(longest, hi - lo + 1);
    }
  }
}

i64 SheetRaster::cell_of(i64 x) const { return floor_div(x - origin_, cell_); }

void SheetRaster::feasible(const std::vector<CellRun>& pattern, i64 x0, i64 x1, i64 y0, i64 y1,
                           std::vector<CellRun>& map) const {
  map.clear();
  const i64 i0 = cell_of(x0), i1 = cell_of(x1), j0 = cell_of(y0), j1 = cell_of(y1);
  if (i0 > i1 || j0 > j1) return;
  Intervals& at = at_;
  Intervals& next = next_;
  for (i64 j = j0; j <= j1; ++j) {
    // First the rows' longest runs alone, then the runs themselves.
    bool room = true;
    for (const CellRun& p : pattern) {
      const i64 r = j + p.b;
      if (r >= 0 && r < ny_ && longest_[static_cast<size_t>(r)] < p.a1 - p.a0 + 1) {
        room = false;
        break;
      }
    }
    if (!room) continue;
    at.assign(1, {i0, i1});
    for (const CellRun& p : pattern) {
      const i64 r = j + p.b;
      if (r < 0 || r >= ny_) continue;  // outside the grid: free
      const i64 need = p.a1 - p.a0 + 1;
      next.clear();
      size_t k = 0;
      // Only the free runs that reach a position still open: from the first that ends at or after the first open
      // position's run, to the last that starts at or before the last one's (the rows are sorted and disjoint).
      const Intervals& row = free_[static_cast<size_t>(r)];
      const i64 reach = at.front().first + p.a1, last = at.back().second + p.a0;
      auto it = std::lower_bound(row.begin(), row.end(), reach,
                                 [](const std::pair<i64, i64>& run, i64 v) { return run.second < v; });
      for (; it != row.end() && it->first <= last; ++it) {
        const i64 lo = it->first, hi = it->second;
        if (hi - lo + 1 < need) continue;
        ++steps;
        const i64 a = lo - p.a0, z = hi - p.a1;  // the positions this run allows
        while (k < at.size() && at[k].second < a) ++k;
        for (size_t m = k; m < at.size() && at[m].first <= z; ++m) {
          next.emplace_back(std::max(a, at[m].first), std::min(z, at[m].second));
        }
        if (k == at.size()) break;
      }
      at.swap(next);
      if (at.empty()) break;
    }
    for (const auto& [lo, hi] : at) map.push_back({j, lo, hi});
  }
}

bool in_map(const std::vector<CellRun>& map, i64 i, i64 j) { return any_in_map(map, i, i, j, j); }

bool any_in_map(const std::vector<CellRun>& map, i64 i0, i64 i1, i64 j0, i64 j1) {
  auto lo = std::lower_bound(map.begin(), map.end(), j0, [](const CellRun& r, i64 v) { return r.b < v; });
  for (; lo != map.end() && lo->b <= j1; ++lo) {
    if (lo->a0 <= i1 && i0 <= lo->a1) return true;
  }
  return false;
}

}  // namespace pnc
