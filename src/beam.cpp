// The beam fill (1.9.0, nest_engine.hpp): one sheet filled by a beam search over partial sheets. The idea is the
// tree search of PackingSolver (MIT, github.com/fontanf/packingsolver: several partial solutions kept per level,
// ranked by a guide); the code is our own, on the engine's candidates and its exact test.
//
// A node is a partial sheet (a SheetState, copied from its parent and extended by one part: nothing is replayed).
// Its children place one more part: an instance of any of the first BEAM_TYPES part types in the remaining order
// that still have instances and a free spot on this node (one type under planned-start order), at every free spot of
// every allowed turn (free_spots; a part that fits a free hole goes into it, as in the other fills). Each spot is
// accepted by free_at, so every node is a valid sheet. The nodes of one level hold the same number of parts; the
// best `width` children of a level are kept, ranked by
//   1. the part area per used length (the far right end of the parts), higher first. For nodes with the same
//      parts this is the shorter used length;
//   2. the waste behind the skyline, lower first: the area left of the skyline (per row of sky_band_, the right
//      end of the inflated parts in that row) less the part area;
//   3. the spot (x, then y), the type's place in the order, the turn's place in its order, the parent's rank.
// Two children holding the same parts at the same spots (reached in another order) count once. A node with no
// child is a finished sheet; the best finished sheet (the larger sum of area^1.5, then the shorter used length,
// then the earlier found) of all widths is the fill. The widths 1, 2, 4, ... run while the fill's share of the
// work lasts (counted: children ranked and parts copied), so the result does not depend on the machine.
//
// No clock and no random numbers; every sort has a total order; the doubles are sums and quotients of areas and
// integer lengths, each one IEEE operation.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "nest_engine.hpp"
#include "profile.hpp"

namespace pnc {

namespace {

inline uint64_t mix(uint64_t x) {
  x += 0x9e3779b97f4a7c15ull;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

inline uint64_t placement_hash(size_t key, const Point& at) {
  return mix(mix(static_cast<uint64_t>(key)) ^ mix(static_cast<uint64_t>(at.first) * 0x100000001b3ull) ^
             static_cast<uint64_t>(at.second));
}

struct Node {
  SheetState sheet;
  std::vector<uint32_t> used;  // per run: instances placed
  std::vector<char> failed;    // per run: no free spot on this node (the sheet only fills up)
  std::vector<i64> sky;        // per row: the right end of the parts
  i64 sky_sum = 0;
  uint64_t hash = 0;
};

struct Child {
  uint32_t parent = 0, run = 0;
  int ri = 0, oi = 0;
  Point at{0, 0};
  double density = 0, waste = 0;
  i64 sky_sum = 0;
  uint64_t hash = 0;
};

inline bool ranked_before(const Child& a, const Child& b) {
  if (a.density != b.density) return a.density > b.density;
  if (a.waste != b.waste) return a.waste < b.waste;
  if (a.at != b.at) return a.at < b.at;
  if (a.run != b.run) return a.run < b.run;
  if (a.oi != b.oi) return a.oi < b.oi;
  return a.parent < b.parent;
}

}  // namespace

// Per (part, turn) key, the right end of the inflated envelope per skyline row: entry k covers the rows k - 1 and
// k of the envelope's own bands (a part's bands do not start on a row of the sheet, so each row takes the larger
// of the two bands that can reach into it). A guide, not a test: rounded outwards, never used for a verdict.
void Engine::make_profiles() {
  for (size_t f = 0; f < width_.size(); ++f) {
    sky_band_ = std::max(sky_band_, (width_[f] + SKY_MAX_ROWS - 1) / SKY_MAX_ROWS);
  }
  profiles_.assign(keys_, {});
  for (size_t p = 0; p < shapes_.size(); ++p) {
    for (int ri = 0; ri < 4; ++ri) {
      if (!shapes_[p].readable || !allowed_[ri]) continue;
      const Turn& turn = shapes_[p].turns[ri];
      const i64 y0 = turn.bounds.y0;
      const size_t bands = static_cast<size_t>((turn.bounds.y1 - y0) / sky_band_ + 1);
      std::vector<i64> right(bands, turn.bounds.x0);
      for (const auto& path : turn.inflated) {
        const size_t n = path.size();
        for (size_t i = 0; i < n; ++i) {
          const Point64 &a = path[i], &b = path[(i + 1) % n];
          const i64 lo = std::min(a.y, b.y), hi = std::max(a.y, b.y);
          const i64 x = std::max(a.x, b.x);  // the whole edge's right end: outwards, and no division
          for (size_t k = static_cast<size_t>((lo - y0) / sky_band_); k <= static_cast<size_t>((hi - y0) / sky_band_) && k < bands; ++k) {
            right[k] = std::max(right[k], x);
          }
        }
      }
      std::vector<i64>& profile = profiles_[p * 4 + static_cast<size_t>(ri)];
      profile.assign(bands + 1, turn.bounds.x0);
      for (size_t k = 0; k <= bands; ++k) {
        if (k > 0) profile[k] = std::max(profile[k], right[k - 1]);
        if (k < bands) profile[k] = std::max(profile[k], right[k]);
      }
    }
  }
}

Filled Engine::beam_fill(size_t f, const std::vector<int>& remaining, const std::vector<Run>& runs) {
  (void)remaining;
  cache_.begin_fill();
  const i64 e = edge_, m = CANDIDATE_MARGIN;
  const size_t types = beam_ == BEAM_ORDERED ? 1 : PNC_TUNE(BEAM_TYPES);
  const size_t rows = static_cast<size_t>(width_[f] / sky_band_ + 2);
  const double band_mm2 = static_cast<double>(sky_band_) / (UNITS_PER_MM * UNITS_PER_MM);
  beam_peak_.assign(runs.size(), 0);
  beam_touched_.assign(runs.size(), 0);

  Filled best;
  bool have = false;
  i64 best_end = 0;
  auto finished = [&](Node& node) {
    // The sums in the order of the plain fills (run by run), so equal sheets compare equal.
    double area = 0, weight = 0;
    for (size_t r = 0; r < runs.size(); ++r) {
      const double a = shapes_[runs[r].part].area;
      for (uint32_t k = 0; k < node.used[r]; ++k) {
        area += a;
        weight += a * std::sqrt(a);
      }
    }
    const i64 end = node.sheet.used_end;
    if (have && !(weight > best.weight || (weight == best.weight && end < best_end))) return;
    have = true;
    best = node.sheet.filled;
    best.area = area;
    best.weight = weight;
    best_end = end;
  };

  const uint64_t start = work();
  std::vector<Point> spots;
  std::vector<Child> children;
  std::vector<uint64_t> taken_hashes;
  for (size_t width = 1; width <= BEAM_MAX_WIDTH; width *= 2) {
    std::vector<Node> level;
    level.emplace_back(Node{SheetState(f, keys_, length_[f], width_[f], cell_size(f)), std::vector<uint32_t>(runs.size(), 0),
                            std::vector<char>(runs.size(), 0), std::vector<i64>(rows, 0), 0, 0});
    level[0].sheet.candidates.push_back({e + m, e + m});
    bool stopped = false;
    while (!level.empty()) {
      if (work() >= beam_stop_ || work() - start >= beam_budget_) {
        stopped = true;
        break;
      }
      children.clear();
      for (size_t ni = 0; ni < level.size(); ++ni) {
        Node& node = level[ni];
        const size_t before = children.size();
        size_t window = 0;
        for (size_t r = 0; r < runs.size() && window < types; ++r) {
          if (node.failed[r] || node.used[r] == runs[r].count) continue;
          const int part = runs[r].part;
          if (!could_fit(part, f)) {
            node.failed[r] = 1;
            continue;
          }
          const size_t from = children.size();
          const Shape& shape = shapes_[part];
          auto add = [&](int ri, int oi, const Point& at) {
            const Turn& turn = shape.turns[ri];
            const std::vector<i64>& profile = profiles_[static_cast<size_t>(part) * 4 + static_cast<size_t>(ri)];
            const i64 row0 = std::max<i64>((at.second + turn.bounds.y0) / sky_band_, 0);
            i64 grown = 0;
            for (size_t k = 0; k < profile.size() && static_cast<size_t>(row0) + k < rows; ++k) {
              const i64 over = at.first + profile[k] - node.sky[static_cast<size_t>(row0) + k];
              if (over > 0) grown += over;
            }
            Child c;
            c.parent = static_cast<uint32_t>(ni);
            c.run = static_cast<uint32_t>(r);
            c.ri = ri;
            c.oi = oi;
            c.at = at;
            c.sky_sum = node.sky_sum + grown;
            const double area = node.sheet.filled.area + shape.area;
            c.density = area / static_cast<double>(std::max(node.sheet.used_end, at.first + turn.w));
            c.waste = static_cast<double>(c.sky_sum) * band_mm2 - area;
            c.hash = node.hash ^ placement_hash(static_cast<size_t>(part) * 4 + static_cast<size_t>(ri), at);
            children.push_back(c);
            work_ += profile.size() / 8 + 2;
          };
          Choice in_hole;
          if (!node.sheet.holed.empty()) first_in_holes(node.sheet, part, in_hole);
          if (in_hole.found) {
            int oi = 0;
            while (turn_at(part, oi) != in_hole.ri) ++oi;
            add(in_hole.ri, oi, in_hole.at);
          } else {
            for (int oi = 0; oi < 4; ++oi) {
              const int ri = turn_at(part, oi);
              if (!allowed_[ri] || shape.repeat[ri] || barred(part, ri)) continue;
              free_spots(node.sheet, part, ri, spots);
              for (const Point& at : spots) add(ri, oi, at);
            }
          }
          if (children.size() == from) {
            node.failed[r] = 1;
            continue;
          }
          beam_touched_[r] = 1;
          ++window;
        }
        if (children.size() == before) finished(node);
      }
      if (children.empty()) break;
      std::sort(children.begin(), children.end(), ranked_before);
      std::vector<Node> next;
      next.reserve(std::min(width, children.size()));
      taken_hashes.clear();
      std::vector<uint32_t> uses(level.size(), 0);
      std::vector<const Child*> kept;
      for (const Child& c : children) {
        if (kept.size() == width) break;
        if (std::find(taken_hashes.begin(), taken_hashes.end(), c.hash) != taken_hashes.end()) continue;
        taken_hashes.push_back(c.hash);
        kept.push_back(&c);
        uses[c.parent] += 1;
      }
      for (const Child* c : kept) {
        Node& parent = level[c->parent];
        const int part = runs[c->run].part;
        const Turn& turn = shapes_[part].turns[c->ri];
        const size_t key = static_cast<size_t>(part) * 4 + static_cast<size_t>(c->ri);
        // The parent's last child takes its state; the others copy it.
        if (--uses[c->parent] == 0) {
          next.push_back(std::move(parent));
        } else {
          next.push_back(parent);
          work_ += 16 * parent.sheet.filled.placed.size() + keys_ / 4 + 64;
        }
        Node& node = next.back();
        Placed spot{};
        uint32_t hint = UINT32_MAX;
        if (!free_at(node.sheet.filled.placed, node.sheet.grid, f, key, turn, c->at.first, c->at.second, spot, hint)) {
          next.pop_back();  // cannot happen: the spot was free on the parent
          continue;
        }
        place(node.sheet, part, c->ri, c->at, std::move(spot), runs[c->run].start + node.used[c->run]);
        node.used[c->run] += 1;
        beam_peak_[c->run] = std::max<size_t>(beam_peak_[c->run], node.used[c->run]);
        const std::vector<i64>& profile = profiles_[key];
        const i64 row0 = std::max<i64>((c->at.second + turn.bounds.y0) / sky_band_, 0);
        for (size_t k = 0; k < profile.size() && static_cast<size_t>(row0) + k < rows; ++k) {
          i64& sky = node.sky[static_cast<size_t>(row0) + k];
          sky = std::max(sky, c->at.first + profile[k]);
        }
        node.sky_sum = c->sky_sum;
        node.hash = c->hash;
      }
      level.swap(next);
    }
    // The next width costs about twice this one: it runs only when the share holds it.
    const uint64_t spent = work() - start;
    if (stopped || spent * 3 >= beam_budget_) break;
  }
  if (!have) return Filled{};
  return best;
}

}  // namespace pnc
