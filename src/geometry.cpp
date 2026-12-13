// Exact integer geometry: see geometry.hpp.

#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "clipper2/clipper.h"

namespace pnc {

double shoelace(const std::vector<std::pair<double, double>>& p) {
  double twice = 0;
  const size_t n = p.size();
  for (size_t i = 0; i < n; ++i) {
    const auto& a = p[i];
    const auto& b = p[(i + 1) % n];
    twice += a.first * b.second - b.first * a.second;
  }
  return std::fabs(twice / 2.0);
}

// Products of differences of up to about 4e9 µm, so in 128 bits.
i128 orient(const Point& p, const Point& q, const Point& r) {
  return static_cast<i128>(q.first - p.first) * (r.second - p.second) -
         static_cast<i128>(q.second - p.second) * (r.first - p.first);
}

bool on_segment(const Point& p, const Point& q, const Point& r) {
  return std::min(p.first, q.first) <= r.first && r.first <= std::max(p.first, q.first) &&
         std::min(p.second, q.second) <= r.second && r.second <= std::max(p.second, q.second);
}

bool segments_cross(const Point& a, const Point& b, const Point& c, const Point& d) {
  const i128 d1 = orient(c, d, a), d2 = orient(c, d, b), d3 = orient(a, b, c), d4 = orient(a, b, d);
  if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) return true;
  return (d1 == 0 && on_segment(c, d, a)) || (d2 == 0 && on_segment(c, d, b)) || (d3 == 0 && on_segment(a, b, c)) ||
         (d4 == 0 && on_segment(a, b, d));
}

// A simple polygon in µm. Consecutive equal points (also the last and the first) are dropped first, since
// rounding to 1 µm can merge near-duplicate vertices; then: at least 3 distinct points, an area, and no edge
// crossing a non-adjacent edge.
bool readable(std::vector<Point>& pts) {
  std::vector<Point> kept;
  kept.reserve(pts.size());
  for (const auto& p : pts) {
    if (kept.empty() || kept.back() != p) kept.push_back(p);
  }
  while (kept.size() > 1 && kept.back() == kept.front()) kept.pop_back();
  pts.swap(kept);
  const size_t n = pts.size();
  if (n < 3) return false;
  std::vector<Point> sorted = pts;
  std::sort(sorted.begin(), sorted.end());
  if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) return false;
  i128 twice = 0;
  for (size_t i = 0; i < n; ++i) {
    twice += static_cast<i128>(pts[i].first) * pts[(i + 1) % n].second -
             static_cast<i128>(pts[(i + 1) % n].first) * pts[i].second;
  }
  if (twice == 0) return false;
  for (size_t i = 0; i < n; ++i) {
    for (size_t j = i + 1; j < n; ++j) {
      if ((j + 1) % n == i || j == (i + 1) % n) continue;
      if (segments_cross(pts[i], pts[(i + 1) % n], pts[j], pts[(j + 1) % n])) return false;
    }
  }
  return true;
}

Point turned_point(const Point& p, int rotation) {
  switch (rotation) {
    case 90: return {-p.second, p.first};
    case 180: return {-p.first, -p.second};
    case 270: return {p.second, -p.first};
    default: return p;
  }
}

// The points turned by `rotation`, their bounding-box minimum moved to (0, 0), in µm. `low`, when given, receives the turned bounding-box minimum that was
// moved to (0, 0), so a hole can be moved with its envelope.
std::vector<Point> turn_points(const std::vector<Point>& points, int rotation, Point* low) {
  std::vector<Point> turned;
  turned.reserve(points.size());
  for (const auto& p : points) turned.push_back(turned_point(p, rotation));
  i64 min_x = turned[0].first, min_y = turned[0].second;
  for (const auto& p : turned) {
    min_x = std::min(min_x, p.first);
    min_y = std::min(min_y, p.second);
  }
  for (auto& p : turned) p = {p.first - min_x, p.second - min_y};
  if (low) *low = {min_x, min_y};
  return turned;
}

Box bounds_of(const Paths64& paths) {
  Box b{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
  for (const auto& path : paths) {
    for (const auto& p : path) {
      b.x0 = std::min(b.x0, p.x);
      b.y0 = std::min(b.y0, p.y);
      b.x1 = std::max(b.x1, p.x);
      b.y1 = std::max(b.y1, p.y);
    }
  }
  return b;
}

Path64 path_of(const std::vector<Point>& points) {
  Path64 path;
  path.reserve(points.size());
  for (const auto& [x, y] : points) path.emplace_back(x, y);
  return path;
}

// Candidate positions inside `inner`, one piece of a hole shrunk by the spacing and the candidate margin: its
// bounding-box minimum (the corner of a rectangular hole) and, on each of the HOLE_ROWS - 1 lines that cut its
// height in equal steps, its leftmost point (rounded up to 1 µm, so into the hole).
void add_hole_candidates(const Path64& inner, std::vector<Point>& out) {
  const Box b = bounds_of(Paths64{inner});
  out.emplace_back(b.x0, b.y0);
  const size_t n = inner.size();
  for (int row = 1; row < HOLE_ROWS; ++row) {
    const i64 y = b.y0 + (b.y1 - b.y0) * row / HOLE_ROWS;
    bool any = false;
    i64 left = 0;
    for (size_t i = 0; i < n; ++i) {
      const Point64& p = inner[i];
      const Point64& q = inner[(i + 1) % n];
      if (p.y == q.y || y < std::min(p.y, q.y) || y >= std::max(p.y, q.y)) continue;
      i128 num = static_cast<i128>(y - p.y) * (q.x - p.x);
      i128 den = q.y - p.y;
      if (den < 0) {
        num = -num;
        den = -den;
      }
      i128 step = num / den;
      if (num > 0 && num % den != 0) ++step;
      const i64 x = p.x + static_cast<i64>(step);
      if (!any || x < left) left = x;
      any = true;
    }
    if (any) out.emplace_back(left, y);
  }
}

double segment_distance(const Point64& p, const Point64& a, const Point64& b) {
  const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
  const double px = static_cast<double>(p.x - a.x), py = static_cast<double>(p.y - a.y);
  const double len = dx * dx + dy * dy;
  const double t = len > 0 ? std::clamp((px * dx + py * dy) / len, 0.0, 1.0) : 0.0;
  // sqrt, not hypot: sqrt is correctly rounded on every platform, hypot is not required to be (glibc and MinGW
  // differ), and this distance decides how far no-fit polygons grow. Values stay far below overflow.
  const double qx = px - t * dx, qy = py - t * dy;
  return std::sqrt(qx * qx + qy * qy);
}


i128 cross3(const Point64& o, const Point64& a, const Point64& b) {
  return static_cast<i128>(a.x - o.x) * (b.y - o.y) - static_cast<i128>(a.y - o.y) * (b.x - o.x);
}

// Convex pieces of the simple counter-clockwise polygon `path` that together are the polygon: an ear-clipping
// triangulation whose diagonals are then removed while both pieces' union stays convex (Hertel-Mehlhorn). Pieces
// without area are left out. Empty when no ear is found (the caller then uses the polygon's edge-pair quads).
std::vector<Path64> convex_pieces(const Path64& path) { return pieces_at(path, convex_piece_indices(path)); }

std::vector<Path64> pieces_at(const Path64& path, const std::vector<std::vector<size_t>>& pieces) {
  std::vector<Path64> out;
  for (const auto& p : pieces) {
    Path64 piece;
    for (size_t t : p) piece.push_back(path[t]);
    out.push_back(std::move(piece));
  }
  return out;
}

// convex_pieces as lists of indices into `path`. They depend on the signs of cross products alone, so a polygon
// moved or turned by a quarter turn, its vertices in the same order, has the same lists.
std::vector<std::vector<size_t>> convex_piece_indices(const Path64& path) {
  const size_t n = path.size();
  std::vector<std::vector<size_t>> pieces;
  std::vector<size_t> ring(n);
  for (size_t i = 0; i < n; ++i) ring[i] = i;
  while (ring.size() > 3) {
    const size_t m = ring.size();
    bool cut = false;
    for (size_t k = 0; k < m && !cut; ++k) {
      const size_t a = ring[(k + m - 1) % m], b = ring[k], c = ring[(k + 1) % m];
      if (cross3(path[a], path[b], path[c]) <= 0) continue;  // reflex or straight
      bool clear = true;
      for (size_t t : ring) {
        if (t == a || t == b || t == c) continue;
        const Point64& q = path[t];
        if (cross3(path[a], path[b], q) >= 0 && cross3(path[b], path[c], q) >= 0 && cross3(path[c], path[a], q) >= 0) {
          clear = false;
          break;
        }
      }
      if (!clear) continue;
      pieces.push_back({a, b, c});
      ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(k));
      cut = true;
    }
    if (!cut) return {};
  }
  if (cross3(path[ring[0]], path[ring[1]], path[ring[2]]) > 0) pieces.push_back(ring);
  // Hertel-Mehlhorn: merge two pieces over a shared edge while the result is convex.
  auto convex = [&](const std::vector<size_t>& p) {
    const size_t m = p.size();
    for (size_t k = 0; k < m; ++k) {
      if (cross3(path[p[k]], path[p[(k + 1) % m]], path[p[(k + 2) % m]]) < 0) return false;
    }
    return true;
  };
  for (bool merged = true; merged;) {
    merged = false;
    for (size_t i = 0; i < pieces.size() && !merged; ++i) {
      for (size_t j = i + 1; j < pieces.size() && !merged; ++j) {
        const auto& p = pieces[i];
        const auto& q = pieces[j];
        // A shared edge: p has (u, v) and q has (v, u).
        for (size_t a = 0; a < p.size() && !merged; ++a) {
          const size_t u = p[a], v = p[(a + 1) % p.size()];
          for (size_t b = 0; b < q.size(); ++b) {
            if (q[b] != v || q[(b + 1) % q.size()] != u) continue;
            std::vector<size_t> joined;
            for (size_t t = 0; t < p.size(); ++t) joined.push_back(p[(a + 1 + t) % p.size()]);  // v ... u
            for (size_t t = 2; t < q.size(); ++t) joined.push_back(q[(b + t) % q.size()]);      // after u in q, up to before v
            if (!convex(joined)) break;
            pieces[i] = std::move(joined);
            pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(j));
            merged = true;
            break;
          }
        }
      }
    }
  }
  return pieces;
}

// The Minkowski sum of two convex counter-clockwise polygons: their edges merged by direction from the lowest
// (then leftmost) vertex of each. Exact in integers.
Path64 convex_sum(const Path64& p, const Path64& q) {
  auto lowest = [](const Path64& r) {
    size_t at = 0;
    for (size_t i = 1; i < r.size(); ++i) {
      if (r[i].y < r[at].y || (r[i].y == r[at].y && r[i].x < r[at].x)) at = i;
    }
    return at;
  };
  const size_t n = p.size(), m = q.size(), a0 = lowest(p), b0 = lowest(q);
  Path64 out;
  out.reserve(n + m);
  size_t i = 0, j = 0;
  Point64 at(p[a0].x + q[b0].x, p[a0].y + q[b0].y);
  while (i < n || j < m) {
    out.push_back(at);
    const Point64& pa = p[(a0 + i) % n];
    const Point64& pb = p[(a0 + i + 1) % n];
    const Point64& qa = q[(b0 + j) % m];
    const Point64& qb = q[(b0 + j + 1) % m];
    const Point64 ep(pb.x - pa.x, pb.y - pa.y), eq(qb.x - qa.x, qb.y - qa.y);
    bool take_p;
    if (i >= n) {
      take_p = false;
    } else if (j >= m) {
      take_p = true;
    } else {
      const i128 c = static_cast<i128>(ep.x) * eq.y - static_cast<i128>(ep.y) * eq.x;
      take_p = c >= 0;  // p's edge turns first (or both point the same way)
    }
    if (take_p) {
      at = Point64(at.x + ep.x, at.y + ep.y);
      ++i;
    } else {
      at = Point64(at.x + eq.x, at.y + eq.y);
      ++j;
    }
  }
  return out;
}

// The outline for the no-fit polygons: the closed `path` (simple, counter-clockwise) simplified by
// Ramer-Douglas-Peucker from NFP_SIMPLIFY until at most `most` vertices are left, split at its lowest-left vertex
// and the vertex farthest from it. `error` bounds the distance between the two outlines walked together: each
// chord is matched to the original vertices it replaces by their running largest projection on it, and the
// distance of matched points is largest at a vertex. So a point farther than `error` from either outline lies on
// the same side of both, and each outline's region lies within `error` of the other's. False when no simplified
// outline is simple and counter-clockwise; with `path` itself when it is short enough (error 0).
bool simplify_outline(const Path64& path, size_t most, Path64& out, i64& error) {
  const size_t n = path.size();
  error = 0;
  if (n <= most) {
    out = path;
    return true;
  }
  size_t a = 0;
  for (size_t i = 1; i < n; ++i) {
    if (path[i].x < path[a].x || (path[i].x == path[a].x && path[i].y < path[a].y)) a = i;
  }
  size_t b = a;
  double far = -1;
  for (size_t i = 0; i < n; ++i) {
    const double dx = static_cast<double>(path[i].x - path[a].x), dy = static_cast<double>(path[i].y - path[a].y);
    if (dx * dx + dy * dy > far) {
      far = dx * dx + dy * dy;
      b = i;
    }
  }
  const size_t i1 = b > a ? b : b + n;  // the chains a..i1 and i1..a + n, as unwrapped indices
  std::vector<char> keep(n);
  std::vector<std::pair<size_t, size_t>> stack;
  for (double eps = NFP_SIMPLIFY; eps < 1e10; eps *= 1.5) {
    std::fill(keep.begin(), keep.end(), 0);
    keep[a] = keep[b] = 1;
    stack.assign({{a, i1}, {i1, a + n}});
    while (!stack.empty()) {
      const auto [i, j] = stack.back();
      stack.pop_back();
      if (j <= i + 1) continue;
      double worst = -1;
      size_t at = i;
      for (size_t k = i + 1; k < j; ++k) {
        const double d = segment_distance(path[k % n], path[i % n], path[j % n]);
        if (d > worst) {
          worst = d;
          at = k;
        }
      }
      if (worst > eps) {
        keep[at % n] = 1;
        stack.push_back({i, at});
        stack.push_back({at, j});
      }
    }
    size_t count = 0;
    for (char k : keep) count += k;
    if (count > most) continue;
    std::vector<Point> pts;
    std::vector<size_t> index;
    for (size_t k = 0; k < n; ++k) {
      if (keep[(a + k) % n]) {
        pts.emplace_back(path[(a + k) % n].x, path[(a + k) % n].y);
        index.push_back(a + k);
      }
    }
    std::vector<Point> check = pts;
    if (!readable(check) || check.size() != pts.size()) return false;
    Path64 simple = path_of(pts);
    if (Clipper2Lib::Area(simple) <= 0) return false;
    double worst = 0;
    for (size_t c = 0; c < index.size(); ++c) {
      const size_t from = index[c], to = c + 1 < index.size() ? index[c + 1] : index[0] + n;
      const Point64& p = path[from % n];
      const Point64& q = path[to % n];
      const double dx = static_cast<double>(q.x - p.x), dy = static_cast<double>(q.y - p.y);
      const double len = dx * dx + dy * dy;
      double t_run = 0;
      for (size_t k = from + 1; k <= to; ++k) {
        const Point64& v = path[k % n];
        const double vx = static_cast<double>(v.x - p.x), vy = static_cast<double>(v.y - p.y);
        const double t = k == to ? 1.0 : std::clamp((vx * dx + vy * dy) / len, 0.0, 1.0);
        t_run = std::max(t_run, t);
        const double qx = vx - t_run * dx, qy = vy - t_run * dy;
        worst = std::max(worst, std::sqrt(qx * qx + qy * qy));  // not hypot: see segment_distance
      }
    }
    error = static_cast<i64>(std::ceil(worst)) + 1;
    out = std::move(simple);
    return true;
  }
  return false;
}

// The edges of `paths` into `out`, indexed by horizontal band and, with `by_x`, by vertical band.
void index_paths(const Paths64& paths, Indexed& out, bool by_x) {
  out = Indexed{};
  for (const auto& path : paths) {
    const size_t n = path.size();
    for (size_t i = 0; i < n; ++i) out.edges.emplace_back(path[i], path[(i + 1) % n]);
  }
  if (out.edges.empty()) return;
  out.box = bounds_of(paths);
  const i64 count = std::clamp<i64>(static_cast<i64>(out.edges.size() / 4), 1, 256);
  auto build = [&](bool along_x, i64& size, std::vector<uint32_t>& start, std::vector<uint32_t>& list) {
    const i64 low = along_x ? out.box.x0 : out.box.y0, high = along_x ? out.box.x1 : out.box.y1;
    size = (high - low) / count + 1;
    start.assign(static_cast<size_t>(count) + 1, 0);
    for (int pass = 0; pass < 2; ++pass) {
      std::vector<uint32_t> fill(start.begin(), start.end() - 1);
      for (uint32_t e = 0; e < out.edges.size(); ++e) {
        const auto& [p, q] = out.edges[e];
        const i64 a = along_x ? std::min(p.x, q.x) : std::min(p.y, q.y);
        const i64 b = along_x ? std::max(p.x, q.x) : std::max(p.y, q.y);
        for (i64 k = (a - low) / size; k <= (b - low) / size; ++k) {
          if (pass == 0) {
            start[static_cast<size_t>(k) + 1] += 1;
          } else {
            list[fill[static_cast<size_t>(k)]++] = e;
          }
        }
      }
      if (pass == 0) {
        for (size_t k = 1; k < start.size(); ++k) start[k] += start[k - 1];
        list.assign(start.back(), 0);
      }
    }
  };
  build(false, out.band_h, out.ystart, out.yedges);
  if (by_x) build(true, out.band_w, out.xstart, out.xedges);
}

// Winding number of (qx, qy) in the indexed paths (non-zero = inside), and whether it lies on an edge. Exact.
int winding_of(const Indexed& p, i64 qx, i64 qy, bool& on_edge) {
  on_edge = false;
  if (p.edges.empty() || qx < p.box.x0 || qx > p.box.x1 || qy < p.box.y0 || qy > p.box.y1) return 0;
  const size_t band = static_cast<size_t>((qy - p.box.y0) / p.band_h);
  int w = 0;
  for (uint32_t k = p.ystart[band]; k < p.ystart[band + 1]; ++k) {
    const auto& [a, b] = p.edges[p.yedges[k]];
    const i128 cross = static_cast<i128>(b.x - a.x) * (qy - a.y) - static_cast<i128>(qx - a.x) * (b.y - a.y);
    if (cross == 0 && std::min(a.x, b.x) <= qx && qx <= std::max(a.x, b.x) && std::min(a.y, b.y) <= qy &&
        qy <= std::max(a.y, b.y)) {
      on_edge = true;
      return 0;
    }
    if (a.y <= qy) {
      if (b.y > qy && cross > 0) ++w;
    } else if (b.y <= qy && cross < 0) {
      --w;
    }
  }
  return w;
}

// Where the segment a-b meets the line x = X, in doubles (a proposal: the collision test decides), rounded down.
static bool cross_near(i64 ax, i64 ay, i64 bx, i64 by, i64 X, i64& y) {
  if (ax == bx || X < std::min(ax, bx) || X > std::max(ax, bx)) return false;
  const double t = static_cast<double>(X - ax) / static_cast<double>(bx - ax);
  y = ay + static_cast<i64>(std::floor(t * static_cast<double>(by - ay)));
  return true;
}

// Where the indexed edges meet the line x = X (`vertical`) or y = X, as points (x, y).
void crossings_of(const Indexed& p, bool vertical, i64 X, std::vector<Point>& out) {
  if (p.edges.empty()) return;
  const i64 low = vertical ? p.box.x0 : p.box.y0, high = vertical ? p.box.x1 : p.box.y1;
  if (X < low || X > high) return;
  const std::vector<uint32_t>& start = vertical ? p.xstart : p.ystart;
  const std::vector<uint32_t>& list = vertical ? p.xedges : p.yedges;
  const size_t band = static_cast<size_t>((X - low) / (vertical ? p.band_w : p.band_h));
  i64 at = 0;
  for (uint32_t k = start[band]; k < start[band + 1]; ++k) {
    const auto& [a, b] = p.edges[list[k]];
    if (vertical) {
      if (cross_near(a.x, a.y, b.x, b.y, X, at)) out.emplace_back(X, at);
    } else if (cross_near(a.y, a.x, b.y, b.x, X, at)) {
      out.emplace_back(at, X);
    }
  }
}

// `list` (sorted) with the sorted points `fresh` merged in, its refused entries dropped (they stay refused on the
// sheet; a point generated again is tested again, with the same answer).
void merge_live(std::vector<Candidate>& list, const std::vector<Point>& fresh, std::vector<Candidate>& scratch) {
  scratch.clear();
  scratch.reserve(list.size() + fresh.size());
  size_t a = 0, b = 0;
  while (a < list.size() || b < fresh.size()) {
    const bool take_list = b >= fresh.size() || (a < list.size() && !(fresh[b] < list[a].p));
    const Candidate next = take_list ? list[a++] : Candidate{fresh[b++], false};
    if (!scratch.empty() && scratch.back().p == next.p) {
      scratch.back().refused = scratch.back().refused || next.refused;
    } else {
      scratch.push_back(next);
    }
  }
  list.clear();
  for (const Candidate& o : scratch) {
    if (!o.refused) list.push_back(o);
  }
}

// The largest disc inside the simple polygon `path`, near enough: the point of a grid over its box (refined twice
// around the best) farthest from the boundary; its radius less 2 µm. Radius 0 when the grid finds no inside point.
static std::pair<Point, double> largest_disc(const Path64& path) {
  const Box b = bounds_of(Paths64{path});
  Indexed index;
  index_paths(Paths64{path}, index, false);
  auto clearance = [&](i64 x, i64 y) {
    bool on_edge = false;
    if (winding_of(index, x, y, on_edge) == 0 || on_edge) return -1.0;
    double d = std::numeric_limits<double>::max();
    for (const auto& [a, c] : index.edges) d = std::min(d, segment_distance(Point64(x, y), a, c));
    return d;
  };
  constexpr int STEPS = 24;
  double best = 0;
  Point at{0, 0};
  i64 x0 = b.x0, y0 = b.y0, w = b.x1 - b.x0, h = b.y1 - b.y0;
  for (int level = 0; level < 3; ++level) {
    for (int i = 0; i <= STEPS; ++i) {
      for (int j = 0; j <= STEPS; ++j) {
        const i64 x = x0 + w * i / STEPS, y = y0 + h * j / STEPS;
        const double d = clearance(x, y);
        if (d > best) {
          best = d;
          at = {x, y};
        }
      }
    }
    w = std::max<i64>(w / 6, 1);
    h = std::max<i64>(h / 6, 1);
    x0 = at.first - w / 2;
    y0 = at.second - h / 2;
  }
  return {at, best > 2.0 ? best - 2.0 : 0.0};
}

// Whether the box lies inside the simple polygon (indexed): its corners strictly inside, no vertex of the polygon
// inside or on it and no edge meeting its sides.
static bool box_inside(const Indexed& poly, const Path64& path, const Box& b) {
  if (b.x0 >= b.x1 || b.y0 >= b.y1) return false;
  const Point corners[4] = {{b.x0, b.y0}, {b.x1, b.y0}, {b.x1, b.y1}, {b.x0, b.y1}};
  for (const Point& c : corners) {
    bool on_edge = false;
    if (winding_of(poly, c.first, c.second, on_edge) == 0 || on_edge) return false;
  }
  for (const auto& v : path) {
    if (v.x >= b.x0 && v.x <= b.x1 && v.y >= b.y0 && v.y <= b.y1) return false;
  }
  for (const auto& [p, q] : poly.edges) {
    for (int k = 0; k < 4; ++k) {
      if (segments_cross({p.x, p.y}, {q.x, q.y}, corners[k], corners[(k + 1) % 4])) return false;
    }
  }
  return true;
}

// A large box inside the simple polygon `path`: the square in its largest inscribed disc, each side then pushed
// out as far as it stays inside (twice round). Empty when there is no disc.
Box inner_box(const Path64& path) {
  Box b{0, 0, -1, -1};
  const auto disc = largest_disc(path);
  Indexed poly;
  index_paths(Paths64{path}, poly, false);
  const i64 half = static_cast<i64>(disc.second / std::sqrt(2.0)) - 2;
  if (half <= 0) return b;
  b = {disc.first.first - half, disc.first.second - half, disc.first.first + half, disc.first.second + half};
  if (!box_inside(poly, path, b)) return Box{0, 0, -1, -1};
  const Box limit = bounds_of(Paths64{path});
  for (int round = 0; round < 2; ++round) {
    for (int side = 0; side < 4; ++side) {
      i64 lo = 0, hi = side == 0 ? b.x0 - limit.x0 : side == 1 ? limit.x1 - b.x1 : side == 2 ? b.y0 - limit.y0 : limit.y1 - b.y1;
      while (lo < hi) {
        const i64 mid = lo + (hi - lo + 1) / 2;
        Box t = b;
        if (side == 0) t.x0 -= mid;
        if (side == 1) t.x1 += mid;
        if (side == 2) t.y0 -= mid;
        if (side == 3) t.y1 += mid;
        if (box_inside(poly, path, t)) lo = mid;
        else hi = mid - 1;
      }
      if (side == 0) b.x0 -= lo;
      if (side == 1) b.x1 += lo;
      if (side == 2) b.y0 -= lo;
      if (side == 3) b.y1 += lo;
    }
  }
  return b;
}

}  // namespace pnc
