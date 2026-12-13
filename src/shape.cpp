// The parts as the fill reads them: per turn the inflated envelope, its index and inner box, the simplified
// outline and its convex pieces, the usable holes and their candidates (nest_engine.hpp).

#include <cstdio>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

#include "clipper2/clipper.h"
#include "nest_engine.hpp"
#include "profile.hpp"

namespace pnc {

namespace {

// The directed edges of paths, sorted: equal lists are equal polygons, whatever vertex each path starts at.
std::vector<std::array<i64, 4>> edge_set(const Paths64& paths) {
  std::vector<std::array<i64, 4>> edges;
  for (const auto& path : paths) {
    const size_t n = path.size();
    for (size_t i = 0; i < n; ++i) edges.push_back({path[i].x, path[i].y, path[(i + 1) % n].x, path[(i + 1) % n].y});
  }
  std::sort(edges.begin(), edges.end());
  return edges;
}

// Everything of a turn the candidates and the tests read, as edge sets: the envelope, the simplified outline,
// and each hole with its simplified outline.
bool same_turn(const Turn& t, const Turn& u) {
  if (t.w != u.w || t.h != u.h || t.holes.size() != u.holes.size() || t.outline_ok != u.outline_ok ||
      t.outline_error != u.outline_error) {
    return false;
  }
  if (edge_set(t.inflated) != edge_set(u.inflated) || edge_set({t.outline}) != edge_set({u.outline})) return false;
  Paths64 th, uh, to, uo;
  for (const Hole& h : t.holes) {
    th.push_back(h.path);
    to.push_back(h.outline);
  }
  for (const Hole& h : u.holes) {
    uh.push_back(h.path);
    uo.push_back(h.outline);
  }
  return edge_set(th) == edge_set(uh) && edge_set(to) == edge_set(uo);
}

}  // namespace

// `input` is what is packed; `drawn`, when given, is the same input before normalisation (normalise.hpp), whose
// areas the parts keep, and `turns` the normalisation of each part.
Engine::Engine(const Input& input, const Input* drawn, std::vector<normalise::Turn> turns)
    : in_(input), drawn_(drawn ? *drawn : input), turns_(std::move(turns)),
      config_(search_config(input.preset, input.seed)) {
  spacing_ = to_units(input.spacing_mm);
  edge_ = to_units(input.edge_mm);
  remnant_min_ = to_units(input.remnant_min_mm);
  sheet_cost_ = input.sheet_cost_m2 * 1e6;
  // The rotation step's turns: 90 allows all four, 180 allows 0 and 180, 0 allows only 0.
  for (int ri = 0; ri < 4; ++ri) {
    allowed_[ri] = input.rotation_step == 90 || ri == 0 || (input.rotation_step == 180 && ri == 2);
  }
  for (const auto& f : input.formats) {
    length_.push_back(to_units(f.length_mm));
    width_.push_back(to_units(f.width_mm));
  }
  // 1.9.0: finer outlines for the no-fit polygons when the part types are few (their number grows with the
  // square of the types): a curved or many-cornered part then keeps its notches, where 8 pieces flattened them.
  plain_weight_ = PNC_TUNE(PLAIN_MANY);
  if (input.parts.size() <= PNC_TUNE(NFP_FINE_TYPES)) {
    nfp_vertices_ = PNC_TUNE(NFP_FINE_VERTICES);
    nfp_pieces_ = PNC_TUNE(NFP_FINE_PIECES);
    plain_weight_ = 10;
  }
  shapes_.reserve(input.parts.size());
  for (size_t p = 0; p < input.parts.size(); ++p) shapes_.push_back(make_shape(input.parts[p], drawn_.parts[p]));
  // Only where the squeeze can run (its bounds on items and types): elsewhere the outlines serve the plain fill
  // alone, and finer ones only slow the first layout.
  uint64_t instances = 0;
  for (const auto& part : input.parts) instances += static_cast<uint64_t>(part.count);
  if (PNC_TUNE_AS(FIDELITY_WORK, config_.fidelity_work()) > 0 && input.search && instances <= SQUEEZE_MAX_ITEMS &&
      input.parts.size() <= config_.sq_types) {
    // Outline fidelity: the finest outlines whose no-fit sums, were every pair of types built at every relative
    // turn, cost at most the preset's fidelity work (FIDELITY_WORK times its work scale) in counted units; the shapes
    // are made again per level, finest first.
    static const size_t LEVELS[][2] = {{240, 64}, {160, 32}, {80, 16}, {40, 8}};
    for (const auto& level : LEVELS) {
      nfp_vertices_ = level[0];
      nfp_pieces_ = level[1];
      if ((config_.fine || PNC_FINE_MAIN) && nfp_vertices_ < 240 && fine_shapes_.empty()) fine_shapes_ = std::move(shapes_);  // the finest level's
      shapes_.clear();
      for (size_t p = 0; p < input.parts.size(); ++p) shapes_.push_back(make_shape(input.parts[p], drawn_.parts[p]));
      uint64_t cost = 0;
      for (size_t x = 0; x < shapes_.size(); ++x) {
        const Turn& ta = shapes_[x].turns[0];
        if (shapes_[x].rect || !ta.outline_ok) continue;
        for (size_t y = x; y < shapes_.size(); ++y) {
          const Turn& tb = shapes_[y].turns[0];
          if (shapes_[y].rect || !tb.outline_ok) continue;
          const uint64_t edges = static_cast<uint64_t>(ta.outline.size()) * tb.outline.size();
          const uint64_t pairs = static_cast<uint64_t>(ta.pieces.size()) * tb.pieces.size();
          cost += 4 * (1500 + 3 * edges + 180 * (pairs ? pairs : edges));
        }
      }
      PNC_ONLY(std::fprintf(stderr, "fidelity %zu/%zu: sum work %llu\n", level[0], level[1], static_cast<unsigned long long>(cost)));
      if (cost <= static_cast<uint64_t>(PNC_TUNE_AS(FIDELITY_WORK, config_.fidelity_work()))) break;
    }
    plain_weight_ = nfp_vertices_ > NFP_MAX_VERTICES ? 10 : PNC_TUNE(PLAIN_MANY);
  }
  for (const auto& shape : shapes_) {
    if (shape.readable && !shape.rect) nfp_ = true;
  }
  // The bounding boxes a part can take: a hole none of them fits in, the spacing included, holds no part.
  std::vector<Point> sizes;
  for (const auto& shape : shapes_) {
    for (int ri = 0; ri < 4 && shape.readable; ++ri) {
      if (allowed_[ri]) sizes.emplace_back(shape.turns[ri].w, shape.turns[ri].h);
    }
  }
  for (size_t p = 0; p < shapes_.size(); ++p) add_holes(shapes_[p], input.parts[p], drawn_.parts[p], sizes);
  for (auto& shape : shapes_) mark_repeats(shape);
  bool holes = false;
  for (const auto& shape : shapes_) {
    for (const auto& turn : shape.turns) holes = holes || !turn.holes.empty();
  }
  // The true-shape fill only where it can differ: some part is not its own bounding box or has a hole.
  shape_mode_ = nfp_ || holes;
  // The search only where the true-shape fills run: rectangles without holes keep the bytes of 1.4.0.
  search_ = input.search && shape_mode_;
  keys_ = shapes_.size() * 4;
  cache_.set_build_limit(config_.nfp_builds());
  fine_cache_.set_build_limit(config_.nfp_builds());
  cache_.reset(shapes_, spacing_);
  if (!fine_shapes_.empty()) fine_cache_.reset(fine_shapes_, spacing_);
  pieces_memo_.clear();
  pieces_memo_.shrink_to_fit();
  if (search_) make_profiles();
  // The raster of the "fits nowhere" test: the origin a margin outside the sheet (half the spacing, 2 µm and two
  // cells), so every cell a part's inflated envelope can cover is on the grid.
  for (size_t f = 0; f < length_.size(); ++f) {
    const i64 longest = std::max(length_[f], width_[f]);
    raster_cell_ = std::max(raster_cell_, (longest + RASTER_MAX_CELLS - 1) / RASTER_MAX_CELLS);
  }
  const i64 margin = spacing_ / 2 + 2 + 2 * raster_cell_;
  raster_origin_ = -raster_cell_ * ((margin + raster_cell_ - 1) / raster_cell_);
  patterns_.assign(keys_, {});
  hole_boxes_.assign(keys_, {});
  for (size_t p = 0; p < shapes_.size(); ++p) {
    for (int ri = 0; ri < 4; ++ri) {
      if (!shapes_[p].readable || !allowed_[ri]) continue;
      const Turn& turn = shapes_[p].turns[ri];
      patterns_[p * 4 + ri] = pattern_of(turn.inflated, raster_cell_, scratch_raster_);
      for (const Hole& hole : turn.holes) {
        const Box& b = hole.bounds;
        hole_boxes_[p * 4 + ri].push_back(Box{b.x0 - 2, b.y0 - 2, b.x1 + 2, b.y1 + 2});
      }
    }
  }
}

void Engine::mark_repeats(Shape& shape) const {
  if (!shape.readable) return;
  for (int oi = 1; oi < 4; ++oi) {
    const int ri = shape.order[oi];
    if (!allowed_[ri]) continue;
    for (int oj = 0; oj < oi && !shape.repeat[ri]; ++oj) {
      const int rj = shape.order[oj];
      if (allowed_[rj] && !shape.repeat[rj] && same_turn(shape.turns[ri], shape.turns[rj])) shape.repeat[ri] = true;
    }
  }
}

Shape Engine::make_shape(const Part& part, const Part& drawn) const {
  Shape shape;
  // A coordinate beyond the bound does not fit (part data, as a polygon that is not simple); its area is
  // never computed, so no infinity reaches the sort or the output.
  for (const auto& [x, y] : part.points) {
    if (!(std::fabs(x) <= MAX_LENGTH_MM && std::fabs(y) <= MAX_LENGTH_MM)) return shape;
  }
  std::vector<Point> pts;
  pts.reserve(part.points.size());
  for (const auto& [x, y] : part.points) pts.emplace_back(to_units(x), to_units(y));
  shape.readable = readable(pts);
  if (!shape.readable) return shape;
  shape.area = shape.outer_area = shoelace(drawn.points);
  shape.points = pts;
  Path64 outline0;  // turn 0's simplified outline, in the input's coordinates
  std::vector<std::vector<size_t>> pieces0;  // its convex pieces, as indices
  std::array<std::array<i128, 2>, 4> centre{};  // per turn: the centroid's y and x, times six times the area
  for (int ri = 0; ri < 4; ++ri) {
    Turn& turn = shape.turns[ri];
    const auto turned = turn_points(pts, ROTATIONS[ri], &turn.low);
    for (size_t i = 0; i < turned.size(); ++i) {
      const Point& a = turned[i];
      const Point& b = turned[(i + 1) % turned.size()];
      const i128 cross = static_cast<i128>(a.first) * b.second - static_cast<i128>(b.first) * a.second;
      centre[ri][0] += (a.second + b.second) * cross;
      centre[ri][1] += (a.first + b.first) * cross;
    }
    Path64 path;
    path.reserve(turned.size());
    for (const auto& [x, y] : turned) {
      path.emplace_back(x, y);
      turn.w = std::max(turn.w, x);
      turn.h = std::max(turn.h, y);
    }
    if (Clipper2Lib::Area(path) < 0) std::reverse(path.begin(), path.end());
    Paths64 outline{path};
    turn.inflated = spacing_ > 0 ? Clipper2Lib::InflatePaths(outline, spacing_ / 2.0, Clipper2Lib::JoinType::Round,
                                                             Clipper2Lib::EndType::Polygon, 2.0, ARC_TOLERANCE)
                                 : outline;
    turn.bounds = bounds_of(turn.inflated);
    index_paths(turn.inflated, turn.index, false);
    if (ri == 0) turn.inner = inner_box(path);
    if (ri > 0) {
      const Box& b0 = shape.turns[0].inner;
      if (b0.x0 < b0.x1) {
        const Point a = sub(turned_point(add({b0.x0, b0.y0}, shape.turns[0].low), ROTATIONS[ri]), turn.low);
        const Point c = sub(turned_point(add({b0.x1, b0.y1}, shape.turns[0].low), ROTATIONS[ri]), turn.low);
        turn.inner = {std::min(a.first, c.first), std::min(a.second, c.second), std::max(a.first, c.first),
                      std::max(a.second, c.second)};
      }
    }
    if (ri == 0) {
      // At most nfp_vertices_ vertices, and fewer (four at a time) while the outline has more than nfp_pieces_
      // convex pieces: the cost of a no-fit polygon grows with the product of the pieces.
      // A bound between the outline's size and the one tried gives that same outline again (the first tolerance
      // that fits is the same), so those bounds are passed over; an outline's pieces are found once (the
      // outline fidelity levels meet the same outlines again).
      for (size_t most = nfp_vertices_; most >= 8;) {
        Path64 simple;
        i64 error = 0;
        if (!simplify_outline(path, most, simple, error)) break;
        turn.outline_ok = true;
        turn.outline_error = error;
        outline0.clear();
        for (const auto& p : simple) outline0.emplace_back(p.x + turn.low.first, p.y + turn.low.second);
        const std::vector<std::vector<size_t>>* found = nullptr;
        for (const auto& known : pieces_memo_) {
          if (known.first == simple) found = &known.second;
        }
        if (!found) {
          pieces_memo_.emplace_back(simple, convex_piece_indices(simple));
          found = &pieces_memo_.back().second;
        }
        pieces0 = *found;
        if (pieces0.size() <= nfp_pieces_) break;
        const size_t below = (most - std::min(most, simple.size())) / 4 * 4 + 4;  // to the first bound under the size
        if (below > most) break;
        most -= below;
      }
    }
    // Every turn's outline is turn 0's turned exactly, so the no-fit polygons of one turn serve the others.
    if (!shape.turns[0].outline_ok) continue;
    turn.outline_ok = true;
    turn.outline_error = shape.turns[0].outline_error;
    turn.outline.clear();
    for (const auto& p : outline0) {
      const Point t = turned_point({p.x, p.y}, ROTATIONS[ri]);
      turn.outline.emplace_back(t.first - turn.low.first, t.second - turn.low.second);
    }
    turn.pieces = pieces_at(turn.outline, pieces0);  // turn 0's lists serve every turn (convex_piece_indices)
  }
  i128 twice = 0;
  for (size_t i = 0; i < pts.size(); ++i) {
    const Point& a = pts[i];
    const Point& b = pts[(i + 1) % pts.size()];
    twice += static_cast<i128>(a.first) * b.second - static_cast<i128>(b.first) * a.second;
  }
  const bool clockwise = twice < 0;
  if (twice < 0) twice = -twice;
  shape.rect = twice == 2 * static_cast<i128>(shape.turns[0].w) * shape.turns[0].h;
  if (!shape.rect) {
    if (clockwise) {
      for (auto& c : centre) c = {-c[0], -c[1]};
    }
    std::sort(shape.order.begin(), shape.order.end(), [&centre](int a, int b) {
      return centre[a] != centre[b] ? centre[a] < centre[b] : a < b;
    });
  }
  return shape;
}

// The part's holes. A hole is used when it is a simple polygon at 1 µm, lies inside the envelope and shares
// no area with an earlier used hole; any other is left out, so the part is solid there. A used hole is taken
// from the part's area. For the fill, each allowed turn keeps the used holes that some part of the input could
// lie in (`sizes`): shrunk by half the spacing for the collision, and their candidate positions.
void Engine::add_holes(Shape& shape, const Part& part, const Part& drawn, const std::vector<Point>& sizes) const {
  if (!shape.readable || part.holes.empty()) return;
  struct Used {
    std::vector<Point> points;
    Path64 path;
    Box box;
  };
  const Paths64 outline{path_of(shape.points)};
  std::vector<Used> used;
  for (size_t h = 0; h < part.holes.size(); ++h) {
    const auto& ring = part.holes[h];
    bool bounded = true;
    for (const auto& [x, y] : ring) {
      bounded = bounded && std::fabs(x) <= MAX_LENGTH_MM && std::fabs(y) <= MAX_LENGTH_MM;
    }
    if (!bounded) continue;
    Used hole;
    hole.points.reserve(ring.size());
    for (const auto& [x, y] : ring) hole.points.emplace_back(to_units(x), to_units(y));
    if (!readable(hole.points)) continue;
    hole.path = path_of(hole.points);
    const Paths64 one{hole.path};
    if (!Clipper2Lib::Difference(one, outline, Clipper2Lib::FillRule::NonZero).empty()) continue;
    hole.box = bounds_of(one);
    bool apart = true;
    for (const Used& other : used) {
      if (overlaps(hole.box, other.box) &&
          !Clipper2Lib::Intersect(one, Paths64{other.path}, Clipper2Lib::FillRule::NonZero).empty()) {
        apart = false;
        break;
      }
    }
    if (!apart) continue;
    shape.area -= shoelace(drawn.holes[h]);
    used.push_back(std::move(hole));
  }
  for (int ri = 0; ri < 4; ++ri) {
    if (!allowed_[ri]) continue;
    Turn& turn = shape.turns[ri];
    const Point low = turn.low;
    for (const Used& hole : used) {
      Path64 path;
      path.reserve(hole.points.size());
      for (const auto& p : hole.points) {
        const Point t = turned_point(p, ROTATIONS[ri]);
        path.emplace_back(t.first - low.first, t.second - low.second);
      }
      const Box box = bounds_of(Paths64{path});
      bool holds = false;
      for (const auto& [w, h] : sizes) {
        if (w + 2 * spacing_ <= box.x1 - box.x0 && h + 2 * spacing_ <= box.y1 - box.y0) {
          holds = true;
          break;
        }
      }
      if (!holds) continue;
      if (Clipper2Lib::Area(path) < 0) std::reverse(path.begin(), path.end());
      const Paths64 one{path};
      for (auto& piece : Clipper2Lib::InflatePaths(one, -(spacing_ / 2.0), Clipper2Lib::JoinType::Round,
                                                   Clipper2Lib::EndType::Polygon, 2.0, ARC_TOLERANCE)) {
        const Box bounds = bounds_of(Paths64{piece});
        Hole shrunk{std::move(piece), bounds, {}, {}, 0, false, {}};
        index_paths(Paths64{shrunk.path}, shrunk.index, false);
        Path64 ccw = shrunk.path;
        if (Clipper2Lib::Area(ccw) < 0) std::reverse(ccw.begin(), ccw.end());
        shrunk.outline_ok = simplify_outline(ccw, NFP_MAX_VERTICES, shrunk.outline, shrunk.outline_error);
        turn.holes.push_back(std::move(shrunk));
      }
      for (const auto& inner : Clipper2Lib::InflatePaths(one, -static_cast<double>(spacing_ + CANDIDATE_MARGIN),
                                                         Clipper2Lib::JoinType::Round,
                                                         Clipper2Lib::EndType::Polygon, 2.0, ARC_TOLERANCE)) {
        const size_t from = turn.hole_candidates.size();
        add_hole_candidates(inner, turn.hole_candidates);
        // Each candidate also goes to the piece that holds its inner piece (by box).
        const Box ib = bounds_of(Paths64{inner});
        for (size_t h = 0; h < turn.holes.size(); ++h) {
          Hole& piece = turn.holes[h];
          if (ib.x0 >= piece.bounds.x0 && ib.y0 >= piece.bounds.y0 && ib.x1 <= piece.bounds.x1 && ib.y1 <= piece.bounds.y1) {
            piece.candidates.insert(piece.candidates.end(), turn.hole_candidates.begin() + static_cast<std::ptrdiff_t>(from),
                                    turn.hole_candidates.end());
            break;
          }
        }
      }
    }
  }
}

// Whether the part's bounding box fits the format, the edge distance included, in some allowed rotation.
bool Engine::could_fit(int part, size_t f) const {
  const Shape& shape = shapes_[part];
  if (!shape.readable) return false;
  for (int ri = 0; ri < 4; ++ri) {
    const Turn& t = shape.turns[ri];
    if (allowed_[ri] && t.w + 2 * edge_ <= length_[f] && t.h + 2 * edge_ <= width_[f]) return true;
  }
  return false;
}

}  // namespace pnc
