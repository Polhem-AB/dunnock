// The no-fit polygons and inner-fit candidates: see nfp.hpp.

#include "nfp.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

#include "clipper2/clipper.h"
#include "profile.hpp"

namespace pnc {

void NfpCache::reset(const std::vector<Shape>& shapes, i64 spacing) {
  shapes_ = &shapes;
  spacing_ = spacing;
  keys_ = shapes.size() * 4;
  if (keys_ <= FLAT_KEYS) pair_index_.assign(keys_ * keys_, 0);
  pairs_.emplace_back();  // index 0: not yet made
}

namespace {

size_t index_bytes(const Indexed& ix) {
  return ix.edges.size() * sizeof(ix.edges[0]) +
         sizeof(uint32_t) * (ix.ystart.size() + ix.yedges.size() + ix.xstart.size() + ix.xedges.size());
}

size_t paths_bytes(const Paths64& paths) {
  size_t n = 0;
  for (const auto& path : paths) n += sizeof(Path64) + path.size() * sizeof(Point64);
  return n;
}

}  // namespace

void NfpCache::count(size_t& field, size_t bytes) {
  field += bytes;
  bytes_ += bytes;
}

// The no-fit polygon of fixed part `a` at turn 0 and moving part `b` at turn `k` (see NfpBase). The Minkowski sum of
// the fixed outline and the reflected moving one is the union of their edge-pair quads with each outline moved
// to a vertex of the other (the quads alone are the sum of the boundaries); it keeps its true holes. It is grown
// by the spacing plus both outline errors and CANDIDATE_MARGIN and OUTER_SLACK with round joins for `proposal`;
// `core` and `outer` follow in tested().
NfpBase& NfpCache::base_of(int a, int b, int k) {
  const uint64_t key = (static_cast<uint64_t>(a) * shapes_->size() + static_cast<uint64_t>(b)) * 4 + k;
  auto found = bases_.find(key);
  if (found != bases_.end()) {
    found->second->used = fill_;
    return *found->second;
  }
  auto& slot = bases_[key];
  slot = std::make_unique<NfpBase>();
  NfpBase& base = *slot;
  base.a = a, base.b = b, base.k = k;
  base.used = fill_;
  base.bytes = sizeof(NfpBase) + 64;
  const Turn& ta = (*shapes_)[a].turns[0];
  const Turn& tb = (*shapes_)[b].turns[k];
  if (!ta.outline_ok || !tb.outline_ok) {
    bytes_ += base.bytes;
    return base;
  }
  const uint64_t work = static_cast<uint64_t>(ta.outline.size()) * tb.outline.size();
  // The counted work (Engine::work): the sum costs about its piece pairs, or its edge pairs without pieces.
  const uint64_t pairs = static_cast<uint64_t>(ta.pieces.size()) * tb.pieces.size();
  work_ += 1500 + 3 * work + 180 * (pairs ? pairs : work);
  ++builds_;
  PNC_COUNT(P_WORK, work);
  PNC_TIME(P_BASE);
  Path64 reflected;
  reflected.reserve(tb.outline.size());
  for (const auto& v : tb.outline) reflected.emplace_back(-v.x, -v.y);
  Paths64& sum = base.sum;
  {
  PNC_TIME(P_B_SUM);
  PNC_COUNT(P_B_PIECES, ta.pieces.size() * tb.pieces.size());
  if (!ta.pieces.empty() && !tb.pieces.empty()) {
    // The sum of the convex pieces pairwise: the reflected moving piece is convex too.
    // 1.9.0: united per fixed piece first, then those unions (the same region; far fewer crossings to sweep
    // than all the pairs at once, which is what lets the outlines keep more pieces).
    Paths64 sums;
    for (const auto& pa : ta.pieces) {
      Paths64 row;
      for (const auto& pb : tb.pieces) {
        Path64 r;
        r.reserve(pb.size());
        for (const auto& v : pb) r.emplace_back(-v.x, -v.y);
        row.push_back(convex_sum(pa, r));
      }
      if (row.size() > 1 && ta.pieces.size() > 1) row = Clipper2Lib::Union(row, Clipper2Lib::FillRule::NonZero);
      sums.insert(sums.end(), row.begin(), row.end());
    }
    sum = sums.size() == 1 ? sums : Clipper2Lib::Union(sums, Clipper2Lib::FillRule::NonZero);
  } else {
    Paths64 pieces = Clipper2Lib::detail::Minkowski(reflected, ta.outline, true, true);
    pieces.push_back(Clipper2Lib::TranslatePath(ta.outline, reflected[0].x, reflected[0].y));
    pieces.push_back(Clipper2Lib::TranslatePath(reflected, ta.outline[0].x, ta.outline[0].y));
    sum = Clipper2Lib::Union(pieces, Clipper2Lib::FillRule::NonZero);
  }
  }
  PNC_TIME(P_B_GROW);
  const i64 errors = ta.outline_error + tb.outline_error;
  const double out_by = static_cast<double>(spacing_ + errors + OUTER_SLACK);
  const double propose_by = out_by + static_cast<double>(CANDIDATE_MARGIN);
  const Paths64 proposal = Clipper2Lib::InflatePaths(sum, propose_by, Clipper2Lib::JoinType::Round,
                                                     Clipper2Lib::EndType::Polygon, 2.0, std::max(propose_by / 4, 1.0));
  index_paths(proposal, base.proposal, true);
  base.ok = true;
  base.bytes += index_bytes(base.proposal) + paths_bytes(sum);
  bytes_ += base.bytes;
  PNC_COUNT(P_BASE_BYTES, base.bytes);
  return base;
}

// `core` grown by the spacing minus both outline errors and CORE_SLACK with round joins (inside the round offset),
// `outer` by the spacing plus both errors and OUTER_SLACK with square joins (outside it).
const NfpBase& NfpCache::tested(const PlacedNfp& ref) {
  NfpBase& base = *ref.base;
  base.used = fill_;
  if (base.tested) return base;
  work_ += 2500;  // two offsets of the sum
  PNC_TIME(P_B_TESTED);
  const Turn& ta = (*shapes_)[base.a].turns[0];
  const Turn& tb = (*shapes_)[base.b].turns[base.k];
  const i64 errors = ta.outline_error + tb.outline_error;
  const double out_by = static_cast<double>(spacing_ + errors + OUTER_SLACK);
  const double core_by = static_cast<double>(spacing_ - errors - CORE_SLACK);
  using Clipper2Lib::EndType;
  using Clipper2Lib::JoinType;
  index_paths(Clipper2Lib::InflatePaths(base.sum, out_by, JoinType::Square, EndType::Polygon), base.outer, false);
  index_paths(core_by == 0 ? base.sum
                           : Clipper2Lib::InflatePaths(base.sum, core_by, JoinType::Round, EndType::Polygon, 2.0,
                                                       std::max(std::fabs(core_by) / 4, 1.0)),
              base.core, false);
  const size_t before = base.bytes;
  base.bytes += index_bytes(base.outer) + index_bytes(base.core) - paths_bytes(base.sum);
  Paths64().swap(base.sum);
  bytes_ = bytes_ + base.bytes - before;
  base.tested = true;
  return base;
}

// Past NFP_BYTES: every pair and inner-fit list goes (they are quick to make again from the bases), then the
// bases, those of a part type with nothing left to place first, then the least recently used (ties: the lower
// key), until three quarters of NFP_BYTES are left. Nothing is in use
// between fills, so no reference is left pointing at what goes.
void NfpCache::begin_fill() {
  ++fill_;
  if (bytes_ <= NFP_BYTES) return;
  PNC_COUNT(P_EVICT, 1);
  pairs_.clear();
  pairs_.emplace_back();
  std::fill(pair_index_.begin(), pair_index_.end(), 0);
  pair_map_.clear();
  ifp_.clear();
  bytes_ -= pair_bytes_ + ifp_bytes_;
  pair_bytes_ = ifp_bytes_ = 0;
  const size_t target = NFP_BYTES / 4 * 3;
  if (bytes_ <= target) return;
  // Sums of a part type with nothing left to place go first: no later sheet of this strategy asks for them.
  std::vector<std::tuple<int, uint64_t, uint64_t>> order;
  order.reserve(bases_.size());
  for (const auto& [key, base] : bases_) {
    const bool live = base->a < static_cast<int>(live_.size()) && live_[base->a] && live_[base->b];
    order.emplace_back(live ? 1 : 0, base->used, key);
  }
  std::sort(order.begin(), order.end());
  for (const auto& [live, used, key] : order) {
    if (bytes_ <= target) break;
    auto found = bases_.find(key);
    bytes_ -= found->second->bytes;
    bases_.erase(found);
    PNC_COUNT(P_EVICTED, 1);
  }
}

// The key in bases_ of the base that the pair of `fixed` and `moving` uses (the lower part fixed at turn 0).
uint64_t NfpCache::base_key(size_t fixed, size_t moving) const {
  const size_t pa = fixed / 4, ra = fixed % 4, pb = moving / 4, rb = moving % 4;
  const bool swap = pa > pb;
  const size_t x = swap ? pb : pa, rx = swap ? rb : ra, y = swap ? pa : pb, ry = swap ? ra : rb;
  return (static_cast<uint64_t>(x) * shapes_->size() + y) * 4 + (ry - rx + 4) % 4;
}

// The pair of the placed (part, turn) key `fixed` and the moving key `moving`, made on first use. Past the build bound
// a pair whose sum is not kept is not made: pairs_[0], exact tests and no proposals.
const PlacedNfp& NfpCache::pair_of(size_t fixed, size_t moving) {
  uint32_t* at;
  if (keys_ <= FLAT_KEYS) {
    at = &pair_index_[fixed * keys_ + moving];
    if (*at) return pairs_[*at];
    if (spent() && !bases_.count(base_key(fixed, moving))) return pairs_[0];
  } else {
    const uint64_t key = static_cast<uint64_t>(fixed) * keys_ + moving;
    auto found = pair_map_.find(key);
    if (found != pair_map_.end()) return pairs_[found->second];
    if (spent() && !bases_.count(base_key(fixed, moving))) return pairs_[0];
    at = &pair_map_[key];
    count(pair_bytes_, 48);
  }
  PlacedNfp ref;
  const int pa = static_cast<int>(fixed / 4), ra = static_cast<int>(fixed % 4);
  const int pb = static_cast<int>(moving / 4), rb = static_cast<int>(moving % 4);
  const Turn &fa = (*shapes_)[pa].turns[ra], &mb = (*shapes_)[pb].turns[rb];
  // target = R_ra (base + low(A, 0) - low(B, k)) - low(A, ra) + low(B, rb), base of (A at 0, B at k = rb - ra);
  // swapped, the pair is the reflection of (B at rb, A at ra).
  const bool swap = pa > pb;
  const int x = swap ? pb : pa, rx = swap ? rb : ra, y = swap ? pa : pb, ry = swap ? ra : rb;
  const int k = (ry - rx + 4) % 4;
  NfpBase& base = base_of(x, y, k);
  ref.rot = rx;
  ref.sign = swap ? -1 : 1;
  ref.off = add(sub(turned_point(sub((*shapes_)[x].turns[0].low, (*shapes_)[y].turns[k].low), ROTATIONS[rx]),
                    (*shapes_)[x].turns[rx].low),
                (*shapes_)[y].turns[ry].low);
  if (base.ok) {
    ref.base = &base;
    const Box& b = base.proposal.box;
    const Point c0 = ref.to_target({b.x0, b.y0}), c1 = ref.to_target({b.x1, b.y1});
    ref.box = {std::min(c0.first, c1.first), std::min(c0.second, c1.second), std::max(c0.first, c1.first),
               std::max(c0.second, c1.second)};
    // Only where the two inflated bounding boxes overlap: elsewhere the bounding-box candidates serve.
    const i64 s = spacing_;
    // The proposal's vertices, in path order: the first point of each indexed edge.
    for (const auto& edge : base.proposal.edges) {
      const Point t = ref.to_target({edge.first.x, edge.first.y});
      if (t.first < fa.w + s && t.first + mb.w > -s && t.second < fa.h + s && t.second + mb.h > -s) {
        ref.points.push_back(t);
      }
    }
    std::sort(ref.points.begin(), ref.points.end());
    ref.points.erase(std::unique(ref.points.begin(), ref.points.end()), ref.points.end());
    if (ref.points.size() > NFP_MAX_POINTS) {
      std::vector<Point> picked;
      picked.reserve(NFP_MAX_POINTS);
      for (size_t i = 0; i < NFP_MAX_POINTS; ++i) picked.push_back(ref.points[i * ref.points.size() / NFP_MAX_POINTS]);
      ref.points.swap(picked);
    }
  }
  PNC_COUNT(P_REFS, 1);
  PNC_COUNT(P_REF_BYTES, sizeof(PlacedNfp) + ref.points.size() * sizeof(Point));
  count(pair_bytes_, sizeof(PlacedNfp) + ref.points.size() * sizeof(Point));
  *at = static_cast<uint32_t>(pairs_.size());
  pairs_.push_back(std::move(ref));
  return pairs_[*at];
}

// Where the pair's proposal crosses the line x = X (`vertical`) or y = X of the target frame, into `out`.
void NfpCache::crossings(const PlacedNfp& ref, bool vertical, i64 X, std::vector<Point>& out) {
  const Point p0 = ref.to_base(vertical ? Point{X, 0} : Point{0, X});
  const Point p1 = ref.to_base(vertical ? Point{X, 1} : Point{1, X});
  const bool base_vertical = p0.first == p1.first;
  const size_t from = out.size();
  crossings_of(ref.base->proposal, base_vertical, base_vertical ? p0.first : p0.second, out);
  for (size_t i = from; i < out.size(); ++i) out[i] = ref.to_target(out[i]);
}

// Inner-fit candidates of the moving key in the fixed key's hole piece `h`: the vertices of the positions where
// the moving outline, grown by half the spacing, its error and the margins, lies inside the piece (simplified),
// relative to the fixed part; at most NFP_MAX_POINTS, evenly picked. Proposals only: each is tested as any other.
const std::vector<Point>& NfpCache::ifp_of(size_t fixed, size_t h, size_t moving) {
  const uint64_t key = (static_cast<uint64_t>(fixed) * 64 + std::min<size_t>(h, 63)) * keys_ + moving;
  auto found = ifp_.find(key);
  if (found != ifp_.end()) return found->second;
  std::vector<Point>& out = ifp_[key];
  const Turn& tm = (*shapes_)[moving / 4].turns[moving % 4];
  const Hole& hole = (*shapes_)[fixed / 4].turns[fixed % 4].holes[h];
  if (!tm.outline_ok || h >= 64) return out;
  PNC_TIME(P_IFP);
  if (!hole.outline_ok) return out;
  const double by =
      static_cast<double>(spacing_ / 2 + tm.outline_error + hole.outline_error + OUTER_SLACK + CANDIDATE_MARGIN);
  for (const auto& simple : Clipper2Lib::InflatePaths(Paths64{hole.outline}, -by, Clipper2Lib::JoinType::Miter,
                                                      Clipper2Lib::EndType::Polygon)) {
    const uint64_t work = static_cast<uint64_t>(simple.size()) * tm.outline.size();
    work_ += work;
    PNC_COUNT(P_WORK, work);
    Path64 reflected;
    for (const auto& v : tm.outline) reflected.emplace_back(-v.x, -v.y);
    // The positions where the moving outline meets the piece's boundary: each boundary edge swept by each
    // convex piece of the reflected outline (convex, so one merge each), else by the outline's edge pairs.
    Paths64 sweep;
    if (!tm.pieces.empty()) {
      std::vector<Path64> mirrored;
      for (const auto& piece : tm.pieces) {
        Path64 r;
        for (const auto& v : piece) r.emplace_back(-v.x, -v.y);
        mirrored.push_back(std::move(r));
      }
      for (size_t i = 0; i < simple.size(); ++i) {
        const Path64 edge{simple[i], simple[(i + 1) % simple.size()]};
        for (const auto& r : mirrored) sweep.push_back(convex_sum(edge, r));
      }
    } else {
      sweep = Clipper2Lib::MinkowskiSum(reflected, simple, true);
    }
    const Paths64 inside = Clipper2Lib::Difference(
        Paths64{Clipper2Lib::TranslatePath(simple, reflected[0].x, reflected[0].y)}, sweep,
        Clipper2Lib::FillRule::NonZero);
    for (const auto& path : inside) {
      for (const auto& v : path) out.emplace_back(v.x, v.y);
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  if (out.size() > NFP_MAX_POINTS) {
    std::vector<Point> picked;
    for (size_t i = 0; i < NFP_MAX_POINTS; ++i) picked.push_back(out[i * out.size() / NFP_MAX_POINTS]);
    out.swap(picked);
  }
  count(ifp_bytes_, 64 + out.size() * sizeof(Point));
  return out;
}

}  // namespace pnc
