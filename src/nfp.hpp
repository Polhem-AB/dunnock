// nfp.hpp: the no-fit polygons of one calculation (1.5.0), built when first asked for and kept for every
// sheet, turn and strategy; and the inner-fit candidates in holes. Past NFP_BYTES (nest_types.hpp) of data, the
// least recently used are dropped between fills and built again when asked (1.8.0): the same data, so the same
// answers.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

#include "geometry.hpp"
#include "nest_types.hpp"

namespace pnc {

// A no-fit polygon of a fixed part `a` at turn 0 and a moving part `b` at turn `k`, in the moving part's position
// relative to the fixed one. `core` lies inside the region where their inflated envelopes share area and `outer`
// holds it; `proposal` (grown 2 µm beyond `outer`) gives the candidates: its vertices and where its edges cross
// lines. `core` and `outer` are made from `sum` when a collision test first asks for them (`tested`).
struct NfpBase {
  bool ok = false;
  bool tested = false;
  int a = 0, b = 0, k = 0;
  Paths64 sum;
  Indexed core, outer, proposal;
  std::vector<double> edge_box;  // per group of EDGE_GROUP edges of `outer`: its box x0, y0, x1, y1
  std::vector<double> edge_dx, edge_dy, edge_len;  // of `outer`'s edges, made on the squeeze's first use
  size_t bytes = 0;   // counted in NfpCache::bytes_
  uint64_t used = 0;  // the fill that used it last
};

// A (fixed part and turn, moving part and turn) pair as its NfpBase moved: target = sign * (R * base + off), with R
// the turn `rot`. Pairs with the fixed part's index above the moving one's use the NfpBase with the two swapped,
// reflected through the origin.
struct PlacedNfp {
  NfpBase* base = nullptr;
  int rot = 0;
  i64 sign = 1;
  Point off{0, 0};
  Box box{0, 0, -1, -1};      // of the proposal, in the target frame
  std::vector<Point> points;  // proposal vertices in the target frame where the inflated boxes overlap

  Point to_target(const Point& p) const {
    const Point t = add(turned_point(p, ROTATIONS[rot]), off);
    return {sign * t.first, sign * t.second};
  }
  Point to_base(const Point& p) const {
    return turned_point(sub({sign * p.first, sign * p.second}, off), ROTATIONS[(4 - rot) % 4]);
  }
};

// The caches of one calculation. Keys are (part, turn) as part * 4 + turn. Everything is made on first use, so a
// fill that asks changes the cache: the engine passes it by reference, never through a const method.
class NfpCache {
 public:
  // `shapes` must outlive the cache and not move.
  void reset(const std::vector<Shape>& shapes, i64 spacing);

  // The pair of the placed key `fixed` and the moving key `moving` (`base` null: none, exact tests only; so past
  // the build bound when its sum is not kept). Valid until the next begin_fill().
  const PlacedNfp& pair_of(size_t fixed, size_t moving);
  // The pair's base with `core` and `outer` made.
  const NfpBase& tested(const PlacedNfp& ref);
  // A fill starts: past NFP_BYTES, the least recently used data is dropped.
  void begin_fill();
  // The part types some instance of which is still to be placed (1), for the order of what is dropped.
  void set_live(const std::vector<char>& live) { live_ = live; }
  // Inner-fit candidates of the moving key in the fixed key's hole piece `h`, relative to the fixed part.
  const std::vector<Point>& ifp_of(size_t fixed, size_t h, size_t moving);
  // Where the pair's proposal crosses the line x = X (`vertical`) or y = X of the target frame, into `out`.
  static void crossings(const PlacedNfp& ref, bool vertical, i64 X, std::vector<Point>& out);
  size_t bytes() const { return bytes_; }
  // The counted work of the sums built (Engine::work): per sum a fixed part and its edge pairs.
  uint64_t work() const { return work_; }
  // The preset's bound on sums built (SearchConfig::nfp_builds), set before the first sum.
  void set_build_limit(uint64_t builds) { build_limit_ = builds; }
  // That many sums have been built: no new sum is made.
  bool spent() const { return builds_ >= build_limit_ + more_builds_ || closed_; }
  void allow_builds(uint64_t more) { more_builds_ = more; }  // a squeeze's extra phase (SearchConfig::extra) may build more
  void close() { closed_ = true; }  // no more sums: the plain fill passed PLAIN_LIMIT

 private:
  NfpBase& base_of(int a, int b, int k);
  // The key in bases_ of the pair's base, see pair_of.
  uint64_t base_key(size_t fixed, size_t moving) const;
  void count(size_t& field, size_t bytes);

  const std::vector<Shape>* shapes_ = nullptr;
  i64 spacing_ = 0;
  size_t keys_ = 0;
  // Bases by (fixed part, moving part, turn difference); the pairs that use them, through a flat index when there
  // are at most FLAT_KEYS keys (else a map).
  static constexpr size_t FLAT_KEYS = 2048;
  std::unordered_map<uint64_t, std::unique_ptr<NfpBase>> bases_;  // by (a * parts + b) * 4 + k
  std::deque<PlacedNfp> pairs_;
  std::vector<uint32_t> pair_index_;
  std::unordered_map<uint64_t, uint32_t> pair_map_;
  uint64_t work_ = 0;   // the counted work of the sums and inner-fit lists built
  size_t bytes_ = 0;    // no-fit polygon data kept, see NFP_BYTES
  size_t pair_bytes_ = 0, ifp_bytes_ = 0;  // of it, the pairs' and the inner-fit candidates'
  uint64_t builds_ = 0; // sums built, see NFP_BUILDS
  uint64_t build_limit_ = NFP_BUILDS;
  bool closed_ = false;
  uint64_t more_builds_ = 0;
  uint64_t fill_ = 0;   // fills begun
  std::vector<char> live_;
  // Inner-fit candidates per (fixed key, hole piece, moving key).
  std::unordered_map<uint64_t, std::vector<Point>> ifp_;
};

}  // namespace pnc
