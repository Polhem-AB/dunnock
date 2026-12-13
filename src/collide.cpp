// The collision test of a candidate (nest_engine.hpp): the grid of placed parts, the quick verdicts (holes, inner
// boxes, the no-fit polygon's core and outer polygons), the hole test and the exact test. Every answer is the exact
// one; -DPNC_CHECK_ORACLE builds check each quick verdict against the exact test.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "clipper2/clipper.h"
#include "nest_engine.hpp"
#include "profile.hpp"

namespace pnc {

namespace {

  // Whether the candidate's inflated envelope at (x, y) lies inside one of the placed part's shrunk holes: then
  // it shares no area with that part's solid. The inflated envelope is one connected region and the shrunk holes
  // lie apart, so a candidate outside every hole collides exactly when it meets the part's inflated envelope.
  // A vertex strictly outside the hole settles it without Clipper2 (same answer).
  bool in_hole(const Turn& turn, i64 x, i64 y, const Placed& other) {
    const i64 dx = x - other.x, dy = y - other.y;
    const Box b{turn.bounds.x0 + dx, turn.bounds.y0 + dy, turn.bounds.x1 + dx, turn.bounds.y1 + dy};
    for (const Hole& hole : other.turn->holes) {
      if (b.x0 < hole.bounds.x0 || b.y0 < hole.bounds.y0 || b.x1 > hole.bounds.x1 || b.y1 > hole.bounds.y1) continue;
      PNC_TIME(P_IN_HOLE);
      // A vertex strictly outside: not inside. Every vertex strictly inside and no edge meeting the hole's: the
      // envelope's boundary lies in the hole's interior, so (the hole being simple) the envelope does. Anything
      // else goes to Clipper2.
      bool outside = false, unsure = false;
      for (const auto& path : turn.inflated) {
        for (const auto& v : path) {
          bool on_edge = false;
          if (winding_of(hole.index, v.x + dx, v.y + dy, on_edge) == 0) {
            if (!on_edge) {
              outside = true;
              break;
            }
            unsure = true;
          }
        }
        if (outside) break;
      }
      if (outside) continue;
      const Indexed& ix = hole.index;
      for (const auto& path : turn.inflated) {
        const size_t n = path.size();
        for (size_t i = 0; i < n && !unsure; ++i) {
          const Point a{path[i].x + dx, path[i].y + dy}, c{path[(i + 1) % n].x + dx, path[(i + 1) % n].y + dy};
          const i64 lo = std::max(std::min(a.second, c.second), ix.box.y0), hi = std::min(std::max(a.second, c.second), ix.box.y1);
          if (lo > hi) continue;
          for (size_t band = static_cast<size_t>((lo - ix.box.y0) / ix.band_h);
               band <= static_cast<size_t>((hi - ix.box.y0) / ix.band_h) && !unsure; ++band) {
            for (uint32_t k = ix.ystart[band]; k < ix.ystart[band + 1]; ++k) {
              const auto& [p, q] = ix.edges[ix.yedges[k]];
              if (segments_cross(a, c, {p.x, p.y}, {q.x, q.y})) {
                unsure = true;
                break;
              }
            }
          }
        }
      }
      if (!unsure) {
#ifdef PNC_CHECK_ORACLE
        if (!Clipper2Lib::Difference(Clipper2Lib::TranslatePaths(turn.inflated, dx, dy), Paths64{hole.path},
                                     Clipper2Lib::FillRule::NonZero).empty()) {
          std::fprintf(stderr, "the hole test passed a part that leaves the hole\n");
          std::abort();
        }
#endif
        return true;
      }
      const Paths64 moved = Clipper2Lib::TranslatePaths(turn.inflated, dx, dy);
      if (Clipper2Lib::Difference(moved, Paths64{hole.path}, Clipper2Lib::FillRule::NonZero).empty()) return true;
    }
    return false;
  }

// A vertex of the candidate's inflated envelope strictly inside the other one's: the two share area, so
// they collide without asking Clipper2. Anything less certain goes to the intersection.
bool vertex_inside(const Paths64& shape, i64 x, i64 y, const Placed& other) {
  for (const auto& path : shape) {
    for (const auto& v : path) {
      const i64 qx = v.x + x, qy = v.y + y;
      if (qx <= other.bounds.x0 || qx >= other.bounds.x1 || qy <= other.bounds.y0 || qy >= other.bounds.y1) continue;
      bool on_edge = false;
      if (winding_of(other.turn->index, qx - other.x, qy - other.y, on_edge) != 0 && !on_edge) return true;
    }
  }
  return false;
}

// A vertex of the placed part's inflated envelope strictly inside the candidate's (at (x, y), bounds `b`).
bool other_vertex_inside(const Turn& turn, i64 x, i64 y, const Box& b, const Placed& other) {
  for (const auto& path : other.shape) {
    for (const auto& v : path) {
      if (v.x <= b.x0 || v.x >= b.x1 || v.y <= b.y0 || v.y >= b.y1) continue;
      bool on_edge = false;
      if (winding_of(turn.index, v.x - x, v.y - y, on_edge) != 0 && !on_edge) return true;
    }
  }
  return false;
}

// The exact test of one nearby part: a vertex of either inflated envelope strictly inside the other's, else the
// intersection (put off in `unsure`, so a cheaper refusal by another part comes first).
bool vertex_collides(const Turn& turn, i64 x, i64 y, const Box& b, const Placed& other) {
  PNC_TIME(P_EXACT);
  return vertex_inside(turn.inflated, x, y, other) || other_vertex_inside(turn, x, y, b, other);
}

  // With -DPNC_CHECK_ORACLE: stops when a quick verdict differs from the exact test.
  void check_oracle(const Turn& turn, i64 x, i64 y, const Box& b, const Placed& other, bool collides,
                           const char* what) {
#ifdef PNC_CHECK_ORACLE
    const bool exact = vertex_collides(turn, x, y, b, other) ||
                       !Clipper2Lib::Intersect(Clipper2Lib::TranslatePaths(turn.inflated, x, y), other.shape,
                                               Clipper2Lib::FillRule::NonZero).empty();
    if (exact != collides) {
      std::fprintf(stderr, "%s\n", what);
      std::abort();
    }
#else
    (void)turn, (void)x, (void)y, (void)b, (void)other, (void)collides, (void)what;
#endif
  }

}  // namespace

// The grid cell: the mean inflated bounding-box side of the parts, so a part spans few cells; at least 1 mm,
// and no more than about a million cells on the sheet.
i64 Engine::cell_size(size_t f) const {
  double sum = 0;
  size_t n = 0;
  for (const auto& shape : shapes_) {
    if (!shape.readable) continue;
    const Box& b = shape.turns[0].bounds;
    sum += static_cast<double>(std::max(b.x1 - b.x0, b.y1 - b.y0));
    ++n;
  }
  const i64 mean = n ? static_cast<i64>(sum / static_cast<double>(n)) : 1000;
  const i64 floor_by_count =
      static_cast<i64>(std::sqrt(static_cast<double>(length_[f]) * static_cast<double>(width_[f]) / 1e6)) + 1;
  return std::max({mean, static_cast<i64>(1000), floor_by_count});
}

// The quick verdict of one nearby part on the moving key at (x, y) (inflated box `b`): no shared box (CLEAR); the
// candidate's box inside a box of the part's shrunk holes (DEFER: the hole test, after the others); two inner
// boxes sharing area, or strictly inside the pair's core (COLLIDES); outside the pair's outer polygon (CLEAR);
// else EXACT. Each is the exact answer where it is given.
Engine::Verdict Engine::quick_test(const Turn& turn, size_t key, i64 x, i64 y, const Box& b, const Placed& other) {
  if (!overlaps(b, other.bounds)) return CLEAR;
  work_ += 6;
  if (boxed_) return COLLIDES;  // past PLAIN_LIMIT: boxes that overlap are refused untested
  PNC_COUNT(P_QUICK, 1);
  for (const Hole& hole : other.turn->holes) {
    if (b.x0 >= hole.bounds.x0 + other.x && b.y0 >= hole.bounds.y0 + other.y && b.x1 <= hole.bounds.x1 + other.x &&
        b.y1 <= hole.bounds.y1 + other.y) {
      return DEFER;
    }
  }
  const Box& oi = other.turn->inner;
  if (turn.inner.x0 + x < oi.x1 + other.x && oi.x0 + other.x < turn.inner.x1 + x &&
      turn.inner.y0 + y < oi.y1 + other.y && oi.y0 + other.y < turn.inner.y1 + y) {
    PNC_COUNT(P_INNER, 1);
    check_oracle(turn, x, y, b, other, true, "inner boxes refused a free position");
    return COLLIDES;
  }
  const PlacedNfp& ref = cache_.pair_of(static_cast<size_t>(other.part) * 4 + other.ri, key);
  if (!ref.base) return EXACT;
  work_ += 8;
  const NfpBase& base = cache_.tested(ref);
  const Point rel = ref.to_base({x - other.x, y - other.y});
  bool on_edge = false;
  if (winding_of(base.core, rel.first, rel.second, on_edge) != 0 && !on_edge) {
    PNC_COUNT(P_CORE, 1);
    check_oracle(turn, x, y, b, other, true, "core refused a free position");
    return COLLIDES;
  }
  if (winding_of(base.outer, rel.first, rel.second, on_edge) == 0 && !on_edge) {
    PNC_COUNT(P_OUTER, 1);
    check_oracle(turn, x, y, b, other, false, "outer passed a colliding position");
    return CLEAR;
  }
  return EXACT;
}

// Whether the moving key at (x, y) is free; then `spot` holds its inflated envelope there. The part that refused
// the key last (`hint`) is asked first, as the next candidate mostly lies near the last; then every nearby part's
// quick verdict, the hole tests, the vertex tests and the intersections of the parts left. The answer is the
// exact one.
bool Engine::free_at(const std::vector<Placed>& placed, Grid& grid, size_t f, size_t key, const Turn& turn, i64 x, i64 y,
                     Placed& spot, uint32_t& hint) {
  PNC_TIME(P_FREE);
  work_ += 12;
  const i64 e = edge_;
  if (x <= e || y <= e || x + turn.w >= length_[f] - e || y + turn.h >= width_[f] - e) return false;
  const Box b{turn.bounds.x0 + x, turn.bounds.y0 + y, turn.bounds.x1 + x, turn.bounds.y1 + y};
  if (hint < placed.size() && quick_test(turn, key, x, y, b, placed[hint]) == COLLIDES) {
    PNC_COUNT(P_HINT, 1);
    return false;
  }
  std::vector<uint32_t>& exact = scratch_exact_;
  std::vector<uint32_t>& deferred = scratch_deferred_;
  exact.clear();
  deferred.clear();
  const uint32_t query = ++grid.query;
  for (i64 j = grid.cy(b.y0); j <= grid.cy(b.y1); ++j) {
    for (i64 i = grid.cx(b.x0); i <= grid.cx(b.x1); ++i) {
      for (uint32_t index : grid.cells[static_cast<size_t>(j * grid.nx + i)]) {
        if (grid.seen[index] == query) continue;
        grid.seen[index] = query;
        switch (quick_test(turn, key, x, y, b, placed[index])) {
          case COLLIDES:
            hint = index;
            return false;
          case DEFER:
            deferred.push_back(index);
            break;
          case EXACT:
            exact.push_back(index);
            break;
          case CLEAR:
            break;
        }
      }
    }
  }
  for (uint32_t index : deferred) {
    work_ += 120;
    if (!in_hole(turn, x, y, placed[index])) exact.push_back(index);
  }
  // The vertex tests of every part left, then the intersections.
  for (uint32_t index : exact) {
    work_ += 30 + (turn.index.edges.size() + placed[index].turn->index.edges.size()) / 6;
    if (vertex_collides(turn, x, y, b, placed[index])) {
      hint = index;
      return false;
    }
  }
  if (!probe_ || !exact.empty()) spot.shape = Clipper2Lib::TranslatePaths(turn.inflated, x, y);
  for (uint32_t index : exact) {
    {
      // An intersection costs about the square of the two envelopes' vertices.
      const uint64_t vertices = turn.index.edges.size() + placed[index].turn->index.edges.size();
      work_ += 20 + vertices * vertices / 180;
    }
    PNC_TIME(P_INTERSECT);
    if (!Clipper2Lib::Intersect(spot.shape, placed[index].shape, Clipper2Lib::FillRule::NonZero).empty()) {
      hint = index;
      return false;
    }
  }
  spot.x = x;
  spot.y = y;
  spot.x1 = x + turn.w;
  spot.bounds = b;
  return true;
}

}  // namespace pnc
