// geometry.hpp: exact integer predicates, outline turning and simplification, convex pieces and sums, edge
// indexes and winding numbers, inner boxes, the candidate lists. Internal to the engine; each function's contract
// is with its definition in geometry.cpp.
#pragma once

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

#include "nest_types.hpp"

namespace pnc {

// Area of a ring in mm (shoelace, absolute value).
double shoelace(const std::vector<std::pair<double, double>>& p);

i128 orient(const Point& p, const Point& q, const Point& r);
bool on_segment(const Point& p, const Point& q, const Point& r);
bool segments_cross(const Point& a, const Point& b, const Point& c, const Point& d);
i128 cross3(const Point64& o, const Point64& a, const Point64& b);
double segment_distance(const Point64& p, const Point64& a, const Point64& b);

// A simple polygon in µm (consecutive equal points dropped first, in place).
bool readable(std::vector<Point>& pts);

Point turned_point(const Point& p, int rotation);
std::vector<Point> turn_points(const std::vector<Point>& points, int rotation, Point* low = nullptr);
Box bounds_of(const Paths64& paths);
Path64 path_of(const std::vector<Point>& points);

void add_hole_candidates(const Path64& inner, std::vector<Point>& out);
std::vector<Path64> convex_pieces(const Path64& path);
std::vector<std::vector<size_t>> convex_piece_indices(const Path64& path);
std::vector<Path64> pieces_at(const Path64& path, const std::vector<std::vector<size_t>>& pieces);
Path64 convex_sum(const Path64& p, const Path64& q);
bool simplify_outline(const Path64& path, size_t most, Path64& out, i64& error);

// The one point-in-polygon index (Indexed): edges by horizontal band, and by vertical band with `by_x`.
void index_paths(const Paths64& paths, Indexed& out, bool by_x);
// Winding number of (qx, qy) (non-zero = inside), and whether it lies on an edge. Exact.
int winding_of(const Indexed& p, i64 qx, i64 qy, bool& on_edge);
// Where the indexed edges meet the line x = X (`vertical`) or y = X, as points (x, y), appended to `out`.
void crossings_of(const Indexed& p, bool vertical, i64 X, std::vector<Point>& out);

// A large axis-parallel box inside the simple polygon `path`; empty (x0 > x1) when none is found.
Box inner_box(const Path64& path);

// A true-shape candidate of a (part, turn) on the sheet, and whether it was refused.
struct Candidate {
  Point p;
  bool refused;
  bool operator<(const Candidate& o) const { return p < o.p; }
};

// `list` (sorted) with the sorted points `fresh` merged in, its refused entries dropped.
void merge_live(std::vector<Candidate>& list, const std::vector<Point>& fresh, std::vector<Candidate>& scratch);

struct PointHash {
  size_t operator()(const Point& p) const {
    return std::hash<i64>()(p.first) * 1000003u ^ std::hash<i64>()(p.second);
  }
};

inline Point add(const Point& a, const Point& b) { return {a.first + b.first, a.second + b.second}; }
inline Point sub(const Point& a, const Point& b) { return {a.first - b.first, a.second - b.second}; }

}  // namespace pnc
