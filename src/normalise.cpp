// Odd-angle normalisation (1.6.0): see normalise.hpp.

#include "normalise.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "geometry.hpp"

namespace pnc {
namespace normalise {
namespace {

using P = std::pair<i64, i64>;

constexpr double MIN_GAIN = 0.01;  // the rectangle must be at least 1 % smaller than the axis-parallel box
constexpr double PI = 3.14159265358979323846;
// Half of the printed angle's last unit (1e-6°), in radians: the most a reader's turn differs from the exact one.
constexpr double ANGLE_ERROR_RAD = 0.5e-6 * PI / 180.0;

inline i128 cross(const P& o, const P& a, const P& b) {
  return static_cast<i128>(a.first - o.first) * (b.second - o.second) -
         static_cast<i128>(a.second - o.second) * (b.first - o.first);
}

inline std::vector<P> hull(std::vector<P> pts) {
  std::sort(pts.begin(), pts.end());
  pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
  if (pts.size() < 3) return pts;
  std::vector<P> h(2 * pts.size());
  size_t k = 0;
  for (size_t i = 0; i < pts.size(); ++i) {
    while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
    h[k++] = pts[i];
  }
  for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
    while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0) --k;
    h[k++] = pts[i - 1];
  }
  h.resize(k - 1);
  return h;
}

// atan(t) for |t| <= 1 with + - * / and sqrt only (each correctly rounded): two halvings of the angle, then the
// series to the 25th power (|t| <= tan(11.25°), the remainder below 1e-20).
inline double atan_ieee(double t) {
  for (int k = 0; k < 2; ++k) t = t / (1.0 + std::sqrt(1.0 + t * t));
  const double t2 = t * t;
  double s = 0;
  for (int n = 25; n >= 1; n -= 2) s = 1.0 / n - t2 * s;
  return 4.0 * t * s;
}

// The direction to turn to the x axis, or none.
inline Turn choose(const std::vector<P>& pts) {
  Turn t;
  const std::vector<P> h = hull(pts);
  if (h.size() < 3) return t;
  i64 x0 = h[0].first, x1 = x0, y0 = h[0].second, y1 = y0;
  for (const auto& p : h) {
    x0 = std::min(x0, p.first), x1 = std::max(x1, p.first);
    y0 = std::min(y0, p.second), y1 = std::max(y1, p.second);
  }
  const double axis = static_cast<double>(x1 - x0) * static_cast<double>(y1 - y0);
  double best = axis;
  i64 bdx = 1, bdy = 0;
  const size_t n = h.size();
  for (size_t i = 0; i < n; ++i) {
    const i64 dx = h[(i + 1) % n].first - h[i].first, dy = h[(i + 1) % n].second - h[i].second;
    i128 dmin = 0, dmax = 0, cmin = 0, cmax = 0;
    for (size_t j = 0; j < n; ++j) {
      const i128 px = h[j].first - h[i].first, py = h[j].second - h[i].second;
      const i128 d = px * dx + py * dy, c = -px * dy + py * dx;
      dmin = std::min(dmin, d), dmax = std::max(dmax, d), cmin = std::min(cmin, c), cmax = std::max(cmax, c);
    }
    const double l2 = static_cast<double>(static_cast<i128>(dx) * dx + static_cast<i128>(dy) * dy);
    const double area = static_cast<double>(dmax - dmin) * static_cast<double>(cmax - cmin) / l2;
    if (area < best) best = area, bdx = dx, bdy = dy;
  }
  if (!(best < axis * (1.0 - MIN_GAIN))) return t;
  // Of the four directions of the rectangle's sides, the one nearest the x axis: dx > 0 and -dx < dy <= dx.
  for (int k = 0; k < 4 && !(bdx > 0 && -bdx < bdy && bdy <= bdx); ++k) {
    const i64 nx = -bdy, ny = bdx;
    bdx = nx, bdy = ny;
  }
  if (bdy == 0) return t;
  const double deg = -atan_ieee(static_cast<double>(bdy) / static_cast<double>(bdx)) * (180.0 / PI);
  t.micro_deg = std::llround(deg * 1e6);
  if (t.micro_deg == 0) return t;
  t.turned = true;
  t.dx = bdx, t.dy = bdy;
  // The reader's error from the rounded angle: per axis at most the angle error times the largest distance between
  // two points (the bounding-box diagonal), so √2 times that in all; the two roundings to 1 µm: √2/2 µm each.
  const double diag = std::sqrt(static_cast<double>(x1 - x0) * static_cast<double>(x1 - x0) +
                                static_cast<double>(y1 - y0) * static_cast<double>(y1 - y0));
  t.grow = static_cast<i64>(std::ceil(std::sqrt(2.0) + std::sqrt(2.0) * ANGLE_ERROR_RAD * diag + 0.05));
  return t;
}

struct Exact {
  std::vector<std::pair<double, double>> points;  // in µm
  Path64 rounded;                                 // the same, rounded to 1 µm, counter-clockwise
};

inline Exact turn_exact(const Turn& t, const std::vector<std::pair<double, double>>& ring) {
  const double l = std::sqrt(static_cast<double>(static_cast<i128>(t.dx) * t.dx + static_cast<i128>(t.dy) * t.dy));
  Exact out;
  for (const auto& [x, y] : ring) {
    const i128 ux = to_units(x), uy = to_units(y);
    const double nx = static_cast<double>(ux * t.dx + uy * t.dy) / l;
    const double ny = static_cast<double>(-ux * t.dy + uy * t.dx) / l;
    out.points.emplace_back(nx, ny);
    out.rounded.emplace_back(std::llround(nx), std::llround(ny));
  }
  if (Clipper2Lib::Area(out.rounded) < 0) std::reverse(out.rounded.begin(), out.rounded.end());
  return out;
}

// The ring offset by `by` µm (miter joins); empty unless the result is one ring (an envelope that closes a slot
// keeps its outer ring: what closes is solid).
inline std::vector<std::pair<double, double>> offset(const Path64& ring, double by, bool outer) {
  Paths64 out = Clipper2Lib::InflatePaths(Paths64{ring}, by, Clipper2Lib::JoinType::Miter,
                                          Clipper2Lib::EndType::Polygon, 2.0);
  const Path64* kept = nullptr;
  size_t positive = 0;
  for (const auto& path : out) {
    if (Clipper2Lib::Area(path) > 0) ++positive, kept = &path;
  }
  std::vector<std::pair<double, double>> mm;
  if (positive != 1 || (!outer && out.size() != 1)) return mm;
  for (const auto& p : *kept) mm.emplace_back(static_cast<double>(p.x) / UNITS_PER_MM, static_cast<double>(p.y) / UNITS_PER_MM);
  return mm;
}

// The union of a rounded ring that is not simple (non-zero winding), grown by `by` µm; empty unless one ring.
inline std::vector<std::pair<double, double>> cleaned(const Path64& ring, double by) {
  const Paths64 whole = Clipper2Lib::Union(Paths64{ring}, Clipper2Lib::FillRule::NonZero);
  const Paths64 out = Clipper2Lib::InflatePaths(whole, by, Clipper2Lib::JoinType::Miter,
                                                Clipper2Lib::EndType::Polygon, 2.0);
  const Path64* kept = nullptr;
  size_t positive = 0;
  for (const auto& path : out) {
    if (Clipper2Lib::Area(path) > 0) ++positive, kept = &path;
  }
  std::vector<std::pair<double, double>> mm;
  if (positive != 1) return mm;
  for (const auto& p : *kept) mm.emplace_back(static_cast<double>(p.x) / UNITS_PER_MM, static_cast<double>(p.y) / UNITS_PER_MM);
  return mm;
}

}  // namespace

std::vector<Turn> run(Input& input) {
  std::vector<Turn> turns(input.parts.size());
  const bool straighten = input.rotation_step == 90 && input.normalise;
  for (size_t i = 0; i < input.parts.size(); ++i) {
    Part& part = input.parts[i];
    bool bounded = !part.points.empty();
    for (const auto& [x, y] : part.points) bounded = bounded && std::fabs(x) <= MAX_LENGTH_MM && std::fabs(y) <= MAX_LENGTH_MM;
    if (!bounded) continue;
    std::vector<P> pts;
    for (const auto& [x, y] : part.points) pts.emplace_back(to_units(x), to_units(y));
    std::vector<P> check = pts;
    Turn t;
    if (!readable(check)) {
      // Cleaned only when the drawing itself is a simple polygon (at 1/1024 µm) that the 1 µm grid made touch or
      // cross itself; a ring that crosses itself as drawn does not fit, as before.
      std::vector<P> fine;
      for (const auto& [x, y] : part.points) fine.emplace_back(std::llround(x * (UNITS_PER_MM * 1024)), std::llround(y * (UNITS_PER_MM * 1024)));
      if (check.size() < 3 || !readable(fine)) continue;
      t.cleaned = true;
      t.grow = 2;  // both roundings to 1 µm (the points and Clipper2's offset), √2/2 µm each
    } else {
      if (!straighten) continue;
      t = choose(pts);
      if (!t.turned) continue;
    }
    const Exact exact = turn_exact(t, part.points);
    std::vector<std::pair<double, double>> grown = t.cleaned ? cleaned(exact.rounded, static_cast<double>(t.grow))
                                                             : offset(exact.rounded, static_cast<double>(t.grow), true);
    std::vector<P> packed;
    for (const auto& [x, y] : grown) packed.emplace_back(to_units(x), to_units(y));
    bool fits = !packed.empty();
    for (const auto& [x, y] : grown) fits = fits && std::fabs(x) <= MAX_LENGTH_MM && std::fabs(y) <= MAX_LENGTH_MM;
    std::vector<P> packed_check = packed;
    if (!fits || !readable(packed_check)) continue;
    // Per quarter turn, the exact part's bounding-box minimum beyond the packed outline's.
    double qx0 = exact.points[0].first, qx1 = qx0, qy0 = exact.points[0].second, qy1 = qy0;
    for (const auto& [x, y] : exact.points) {
      qx0 = std::min(qx0, x), qx1 = std::max(qx1, x), qy0 = std::min(qy0, y), qy1 = std::max(qy1, y);
    }
    i64 px0 = packed[0].first, px1 = px0, py0 = packed[0].second, py1 = py0;
    for (const auto& [x, y] : packed) {
      px0 = std::min(px0, x), px1 = std::max(px1, x), py0 = std::min(py0, y), py1 = std::max(py1, y);
    }
    const double qb[4] = {qx0, qy0, qx1, qy1};
    const double pb[4] = {static_cast<double>(px0), static_cast<double>(py0), static_cast<double>(px1),
                          static_cast<double>(py1)};
    // turned_point: 90 (x, y) -> (-y, x), 180 -> (-x, -y), 270 -> (y, -x); the minimum of the turned box per turn.
    for (int ri = 0; ri < 4; ++ri) {
      auto low = [ri](const double* b) -> std::pair<double, double> {
        switch (ri) {
          case 1: return {-b[3], b[0]};
          case 2: return {-b[2], -b[3]};
          case 3: return {b[1], -b[2]};
          default: return {b[0], b[1]};
        }
      };
      const auto q = low(qb), p = low(pb);
      t.low_x[ri] = q.first - p.first;
      t.low_y[ri] = q.second - p.second;
    }
    for (auto& hole : part.holes) {
      bool hole_bounded = !hole.empty();
      for (const auto& [x, y] : hole) hole_bounded = hole_bounded && std::fabs(x) <= MAX_LENGTH_MM && std::fabs(y) <= MAX_LENGTH_MM;
      std::vector<P> hole_check;
      for (const auto& [x, y] : hole) {
        if (hole_bounded) hole_check.emplace_back(to_units(x), to_units(y));
      }
      if (!hole_bounded || !readable(hole_check)) {
        hole.clear();
        continue;
      }
      hole = offset(turn_exact(t, hole).rounded, -static_cast<double>(t.grow), false);
    }
    part.points = std::move(grown);
    turns[i] = t;
  }
  return turns;
}

}  // namespace normalise
}  // namespace pnc
