// The candidates and the fill of one sheet (nest_engine.hpp): the box fill of 1.4.0 and the two true-shape fills
// (bottom-left over the turns, and Minimum Length), with holes first.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "nest_engine.hpp"
#include "profile.hpp"

namespace pnc {

// The cells of the positions on the sheet where the part at turn `ri` may be free (raster.hpp), into `map`; false
// when the turn has no pattern (no map: every position may be). The cells of the parts placed since the last
// question are blocked first. A position outside the map is not free: its pattern meets a blocked cell.
bool Engine::feasible_map(SheetState& sheet, int part, int ri, std::vector<CellRun>& map) {
  if (boxed_) return false;
  PNC_TIME(P_MAP);
  const size_t f = sheet.filled.format;
  const std::vector<Placed>& placed = sheet.filled.placed;
  if (!sheet.raster.made()) {
    sheet.raster = SheetRaster(raster_origin_, raster_cell_, length_[f], width_[f], -raster_origin_);
  }
  std::vector<CellRun>& runs = scratch_runs_;
#ifdef PNC_PROFILE
  const auto u0 = std::chrono::steady_clock::now();
#endif
  for (size_t q = sheet.raster_seen; q < placed.size(); ++q) {
    const Placed& other = placed[q];
    inside_cells(other.turn->inflated, hole_boxes_[static_cast<size_t>(other.part) * 4 + other.ri], other.x, other.y,
                 raster_origin_, raster_cell_, runs, scratch_raster_);
    sheet.raster.block(runs);
    work_ += 250 + PNC_TUNE(BLOCK_W) * (runs.size() + other.turn->index.edges.size());
  }
  sheet.raster_seen = placed.size();
#ifdef PNC_PROFILE
  g_prof.t[P_RASTER] += std::chrono::duration<double>(std::chrono::steady_clock::now() - u0).count();
#endif
  const std::vector<CellRun>& pattern = patterns_[static_cast<size_t>(part) * 4 + static_cast<size_t>(ri)];
  if (pattern.empty()) return false;
  const Turn& turn = shapes_[part].turns[ri];
  const i64 e = edge_;
  const uint64_t steps0 = sheet.raster.steps;
  sheet.raster.feasible(pattern, e + 1, length_[f] - e - turn.w - 1, e + 1, width_[f] - e - turn.h - 1, map);
  const uint64_t map_work = 200 + (sheet.raster.steps - steps0) * PNC_TUNE(MAP_W) / 8;
  work_ += map_work;
  if (map.empty()) PNC_COUNT(P_MAP_EMPTY, 1);
  return true;
}

// The true-shape candidates that the placed parts from `from` on add for the moving key: hole centres, and for a
// pair that is not two rectangles its no-fit polygon's vertices and where its edges cross the lines of the shared
// candidates near it and the lower and left edge distance.
void Engine::own_candidates(const SheetState& sheet, size_t from, size_t key, const Turn& turn,
                            const std::vector<CellRun>* map, std::vector<Point>& fresh) {
  const Filled& filled = sheet.filled;
  const std::vector<Point>& candidates = sheet.candidates;
  PNC_TIME(P_GEN);
  const int part = static_cast<int>(key / 4);
  const i64 e = edge_, m = CANDIDATE_MARGIN;
  const i64 slack = spacing_ + 2 * CANDIDATE_MARGIN;
  std::vector<Point>& crossings = scratch_crossings_;
  std::vector<i64>& xs = scratch_xs_;
  std::vector<i64>& ys = scratch_ys_;
  for (size_t q = from; q < filled.placed.size(); ++q) {
    const Placed& other = filled.placed[q];
    work_ += 6;
    if (map) {
      // Every candidate this part adds lies where the two outlines, grown by the no-fit polygon's margins, meet:
      // the parts' envelopes within the spacing, twice both outline errors and 20 µm of each other (its holes'
      // centres lie inside its box). With no cell of the map that close to its box it adds none that can be
      // free: it is skipped, and no pair is made.
      const i64 d = spacing_ + 2 * (other.turn->outline_error + turn.outline_error) + 20;
      const SheetRaster& r = sheet.raster;
      const i64 i0 = r.cell_of(other.x - turn.w - d), i1 = r.cell_of(other.x + other.turn->w + d);
      const i64 j0 = r.cell_of(other.y - turn.h - d), j1 = r.cell_of(other.y + other.turn->h + d);
#ifndef PNC_CHECK_ORACLE  // the oracle build makes them, and checks that each is refused
      if (!any_in_map(*map, i0, i1, j0, j1)) {
        PNC_COUNT(P_SKIP_PART, 1);
        continue;
      }
#else
      (void)i0, (void)i1, (void)j0, (void)j1;
#endif
    }
    for (const Hole& hole : other.turn->holes) {
      // Only where the margin holds on both sides, as at the hole's corner.
      if (hole.bounds.x1 - hole.bounds.x0 < turn.w + slack || hole.bounds.y1 - hole.bounds.y0 < turn.h + slack) {
        continue;
      }
      fresh.emplace_back(other.x + (hole.bounds.x0 + hole.bounds.x1 - turn.w) / 2,
                         other.y + (hole.bounds.y0 + hole.bounds.y1 - turn.h) / 2);
    }
    if (shapes_[other.part].rect && shapes_[part].rect) continue;
    const PlacedNfp& ref = cache_.pair_of(static_cast<size_t>(other.part) * 4 + other.ri, key);
    if (!ref.base) continue;
    for (const Point& v : ref.points) fresh.emplace_back(other.x + v.first, other.y + v.second);
    // The part slides along the placed one until it meets a neighbour's side or the edge distance.
    const i64 x0 = ref.box.x0 + other.x, x1 = ref.box.x1 + other.x;
    const i64 y0 = ref.box.y0 + other.y, y1 = ref.box.y1 + other.y;
    xs.assign(1, e + m);
    ys.assign(1, e + m);
    for (auto it = std::lower_bound(candidates.begin(), candidates.end(), Point{x0, INT64_MIN});
         it != candidates.end() && it->first <= x1; ++it) {
      if (it->second < y0 || it->second > y1) continue;
      xs.push_back(it->first);
      ys.push_back(it->second);
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    crossings.clear();
    for (i64 X : xs) NfpCache::crossings(ref, true, X - other.x, crossings);
    for (i64 Y : ys) NfpCache::crossings(ref, false, Y - other.y, crossings);
    // Thinned evenly in sorted order when there are too many; else the fill sorts them with the rest.
    if (crossings.size() > NFP_MAX_CROSSINGS) {
      std::sort(crossings.begin(), crossings.end());
      crossings.erase(std::unique(crossings.begin(), crossings.end()), crossings.end());
    }
    const size_t keep = std::min(crossings.size(), NFP_MAX_CROSSINGS);
    for (size_t k = 0; k < keep; ++k) {
      const Point& c = crossings[k * crossings.size() / keep];
      fresh.emplace_back(c.first + other.x, c.second + other.y);
    }
    const uint64_t gen_work = 40 + (ref.points.size() * (2 + xs.size() + ys.size()) + 4 * crossings.size()) * PNC_TUNE(GEN_W) / 8;
    work_ += gen_work;
  }
}

// Holes first (SHAPE and LENGTH): a part that fits a free hole goes into it, lowest-left first, before any spot
// outside (else true-shape spots around a ring take the parts its hole could hold). Every allowed turn takes the
// holes placed since it last looked, so each key's list stays current even after a turn has found a spot.
void Engine::first_in_holes(SheetState& sheet, int part, Choice& best) {
  const i64 e = edge_;
  const size_t f = sheet.filled.format;
  std::vector<Point>& inside = scratch_inside_;
  std::vector<Candidate>& merged = scratch_merged_;
  for (int oi = 0; oi < 4; ++oi) {
    const int ri = turn_at(part, oi);
    if (!allowed_[ri] || shapes_[part].repeat[ri] || barred(part, ri)) continue;
    const Turn& turn = shapes_[part].turns[ri];
    const size_t key = static_cast<size_t>(part) * 4 + static_cast<size_t>(ri);
    KeyState& state = sheet.keys[key];
#ifndef PNC_CHECK_ORACLE
    if (state.nowhere) continue;
#endif
    std::vector<Candidate>& list = state.in_holes;
    inside.clear();
    const i64 slack = spacing_ + 2 * CANDIDATE_MARGIN;
    for (size_t h = state.holes_seen; h < sheet.holed.size(); ++h) {
      const Placed& other = sheet.filled.placed[sheet.holed[h]];
      const size_t other_key = static_cast<size_t>(other.part) * 4 + other.ri;
      // Only holes whose box can hold the part's inflated box: elsewhere the part would cross the hole's edge.
      for (size_t hi = 0; hi < other.turn->holes.size(); ++hi) {
        const Hole& hole = other.turn->holes[hi];
        if (hole.bounds.x1 - hole.bounds.x0 < turn.w + spacing_ || hole.bounds.y1 - hole.bounds.y0 < turn.h + spacing_) {
          continue;
        }
        for (const Point& c : hole.candidates) inside.emplace_back(other.x + c.first, other.y + c.second);
        if (hole.bounds.x1 - hole.bounds.x0 < turn.w + slack || hole.bounds.y1 - hole.bounds.y0 < turn.h + slack) {
          continue;
        }
        inside.emplace_back(other.x + (hole.bounds.x0 + hole.bounds.x1 - turn.w) / 2,
                            other.y + (hole.bounds.y0 + hole.bounds.y1 - turn.h) / 2);
        for (const Point& v : cache_.ifp_of(other_key, hi, key)) inside.emplace_back(other.x + v.first, other.y + v.second);
      }
    }
    state.holes_seen = sheet.holed.size();
    if (!inside.empty()) {
      std::sort(inside.begin(), inside.end());
      merge_live(list, inside, merged);
    }
    for (Candidate& entry : list) {
      const Point c = entry.p;
      if (best.found && c >= best.at) break;
      if (entry.refused) continue;
      if (state.refused.count(c)) {
        entry.refused = true;
        continue;
      }
      Placed spot{};
      if (c.first + turn.w + e > length_[f] || c.second + turn.h + e > width_[f] ||
          !free_at(sheet.filled.placed, sheet.grid, f, key, turn, c.first, c.second, spot, state.hint)) {
        entry.refused = true;
        continue;
      }
#ifdef PNC_CHECK_ORACLE
      if (state.nowhere) {
        std::fprintf(stderr, "a turn mapped as fitting nowhere fits in a hole\n");
        std::abort();
      }
#endif
      best.found = true;
      best.at = c;
      best.ri = ri;
      best.spot = std::move(spot);
      PNC_COUNT(P_WIN_HOLE, 1);
      break;
    }
  }
}

// The lowest-left free spot of the part at turn `ri` over the shared candidates and (SHAPE, LENGTH) its own
// true-shape candidates, in one sorted order, into `best` when it lies below `best`. `score_best` (LENGTH, the best
// turn's score so far, or null) stops the scan once no spot of this turn can beat it.
void Engine::scan_turn(SheetState& sheet, int part, int ri, Mode mode, const std::array<i64, 3>* score_best,
                       Choice& best) {
  const i64 e = edge_;
  const size_t f = sheet.filled.format;
  const bool own_mode = mode != BOX;
  const Turn& turn = shapes_[part].turns[ri];
  const size_t key = static_cast<size_t>(part) * 4 + static_cast<size_t>(ri);
  KeyState& state = sheet.keys[key];
  const std::vector<Point>& candidates = sheet.candidates;
  size_t& run = state.prefix;
  // A turn with much to test (the candidates of many placed parts to make, or many shared candidates left),
  // when some part is not a rectangle, first maps where it may be free (feasible_map): with no such cell it is
  // skipped for the rest of the sheet (it only fills up), and candidates outside the map are refused untested.
  const std::vector<CellRun>* map = nullptr;
  if (nfp_ && !state.nowhere) {
    const size_t pending = own_mode ? sheet.filled.placed.size() - state.own_seen : candidates.size() - run;
    if (pending >= (own_mode ? NOWHERE_FROM : NOWHERE_FROM_BOX) && feasible_map(sheet, part, ri, scratch_map_)) {
      if (scratch_map_.empty()) state.nowhere = true;
      map = &scratch_map_;
    }
  }
#ifndef PNC_CHECK_ORACLE  // the oracle build scans a dead turn too: every candidate must be refused
  if (state.nowhere) return;
#endif
  const SheetRaster& raster = sheet.raster;
  auto outside = [&](const Point& c) {
    if (!map || in_map(*map, raster.cell_of(c.first), raster.cell_of(c.second))) return false;
#ifdef PNC_CHECK_ORACLE
    Placed probe{};
    uint32_t hint = UINT32_MAX;
    if (free_at(sheet.filled.placed, sheet.grid, f, key, turn, c.first, c.second, probe, hint)) {
      std::fprintf(stderr, "the feasibility map refused a free position\n");
      std::abort();
    }
#endif
    return true;
  };
  size_t mine_end = 0, mine_start = 0;
  std::vector<Candidate>* mine = nullptr;
  if (own_mode) {
    std::vector<Candidate>& list = state.own;
    if ((nfp_ || !sheet.holed.empty()) && state.own_seen < sheet.filled.placed.size()) {
      std::vector<Point>& fresh = scratch_fresh_;
      fresh.clear();
      own_candidates(sheet, state.own_seen, key, turn, map, fresh);
      PNC_COUNT(P_GENPTS, fresh.size());
      state.own_seen = sheet.filled.placed.size();
      // Each new candidate is tested now and kept only when free: the sheet only fills up, so a refusal now is the
      // refusal the scan would give, and only the few free ones need sorting.
      Placed probe{};
      fresh.erase(std::remove_if(fresh.begin(), fresh.end(),
                                 [&](const Point& c) {
                                   if (c.first <= e || c.second <= e || c.first + turn.w >= length_[f] - e ||
                                       c.second + turn.h >= width_[f] - e) {
                                     return true;
                                   }
                                   if (outside(c)) return true;
                                   PNC_COUNT(P_TEST, 1);
                                   return !free_at(sheet.filled.placed, sheet.grid, f, key, turn, c.first, c.second,
                                                   probe, state.hint);
                                 }),
                  fresh.end());
      if (!fresh.empty()) {
        PNC_TIME(P_MERGE);
        std::sort(fresh.begin(), fresh.end());
        merge_live(list, fresh, scratch_merged_);
        state.own_prefix = 0;
      }
    }
    mine = &list;
    mine_end = list.size();
    mine_start = state.own_prefix;
  }
  // The shared and the own candidates in one sorted order; each refused run advances as before. An own candidate
  // keeps its refusal in its entry, a shared one in `state.refused`.
  size_t& mine_run = own_mode ? state.own_prefix : mine_start;
  for (size_t k = run, j = mine_start; k < candidates.size() || j < mine_end;) {
    const bool from_mine = j < mine_end && (k >= candidates.size() || (*mine)[j].p < candidates[k]);
    const Point c = from_mine ? (*mine)[j].p : candidates[k];
    if (best.found && c >= best.at) break;
    // LENGTH: the score only grows along the sorted candidates, so once it reaches the best turn's, this turn
    // cannot win (a tie goes to the earlier turn): the same choice, fewer tests.
    if (score_best &&
        std::array<i64, 3>{std::max(c.first + turn.w, sheet.used_end), c.first, c.second} >= *score_best) {
      break;
    }
    const auto [x, y] = c;
    Placed spot{};
    const bool tried = !(x + turn.w + e > length_[f] || y + turn.h + e > width_[f] ||
                         (from_mine ? (*mine)[j].refused : state.refused.count(c) != 0) || outside(c));
    if (tried) PNC_COUNT(P_TEST, 1);
    const bool no = !tried || !free_at(sheet.filled.placed, sheet.grid, f, key, turn, x, y, spot, state.hint);
    if (no) {
      if (from_mine) {
        (*mine)[j].refused = true;
        if (j == mine_run) ++mine_run;
        ++j;
      } else {
        state.refused.insert(c);
        if (k == run) ++run;
        ++k;
      }
      continue;
    }
    best.found = true;
    best.at = c;
    best.ri = ri;
    best.spot = std::move(spot);
    PNC_COUNT(from_mine ? P_WIN_OWN : P_WIN_SHARED, 1);
    break;
  }
}

// Puts the part at turn `ri` on the sheet at the free spot `at` (`spot` from free_at), as the instance `slot` of
// the remaining list: the placed part, its right and top corner and its holes' candidates, the grid, the sums.
void Engine::place(SheetState& sheet, int part, int ri, const Point& at, Placed&& spot, size_t slot) {
  const i64 s = spacing_, m = CANDIDATE_MARGIN;
  const Turn& turn = shapes_[part].turns[ri];
  spot.part = part;
  spot.rotation = ROTATIONS[ri];
  spot.ri = ri;
  if (!turn.holes.empty()) sheet.holed.push_back(sheet.filled.placed.size());
  const i64 x1 = at.first + turn.w, y1 = at.second + turn.h;
  sheet.used_end = std::max(sheet.used_end, x1);
  std::vector<Point> offered{{x1 + s + m, at.second}, {at.first, y1 + s + m}};
  for (const Point& h : turn.hole_candidates) offered.emplace_back(at.first + h.first, at.second + h.second);
  spot.turn = &turn;
  for (const Point& c : offered) {
    auto it = std::lower_bound(sheet.candidates.begin(), sheet.candidates.end(), c);
    if (it != sheet.candidates.end() && *it == c) continue;
    const size_t index = static_cast<size_t>(it - sheet.candidates.begin());
    sheet.candidates.insert(it, c);
    for (KeyState& state : sheet.keys) state.prefix = std::min(state.prefix, index);
  }
  sheet.grid.add(static_cast<uint32_t>(sheet.filled.placed.size()), spot.bounds);
  sheet.filled.placed.push_back(std::move(spot));
  sheet.filled.taken.push_back(slot);
  sheet.filled.area += shapes_[part].area;
  // area^1.5 as area * sqrt(area): sqrt is correctly rounded everywhere, pow is not (Linux and Windows wheels).
  sheet.filled.weight += shapes_[part].area * std::sqrt(shapes_[part].area);
}

// Every free spot of the part at turn `ri` among the shared candidates and its true-shape candidates, sorted, into
// `out` (the beam fill's children; scan_turn stops at the first). The lists are brought up to date as scan_turn
// does, without the map of free cells.
void Engine::free_spots(SheetState& sheet, int part, int ri, std::vector<Point>& out) {
  const i64 e = edge_;
  const size_t f = sheet.filled.format;
  const Turn& turn = shapes_[part].turns[ri];
  const size_t key = static_cast<size_t>(part) * 4 + static_cast<size_t>(ri);
  KeyState& state = sheet.keys[key];
  out.clear();
  if (turn.w + 2 * e >= length_[f] || turn.h + 2 * e >= width_[f]) return;
  Placed probe{};
  probe_ = true;
  auto is_free = [&](const Point& c) {
    return c.first > e && c.second > e && c.first + turn.w < length_[f] - e && c.second + turn.h < width_[f] - e &&
           free_at(sheet.filled.placed, sheet.grid, f, key, turn, c.first, c.second, probe, state.hint);
  };
  std::vector<Candidate>& list = state.own;
  if ((nfp_ || !sheet.holed.empty()) && state.own_seen < sheet.filled.placed.size()) {
    std::vector<Point>& fresh = scratch_fresh_;
    fresh.clear();
    own_candidates(sheet, state.own_seen, key, turn, nullptr, fresh);
    state.own_seen = sheet.filled.placed.size();
    fresh.erase(std::remove_if(fresh.begin(), fresh.end(), [&](const Point& c) { return !is_free(c); }), fresh.end());
    if (!fresh.empty()) {
      std::sort(fresh.begin(), fresh.end());
      merge_live(list, fresh, scratch_merged_);
      state.own_prefix = 0;
    }
  }
  for (Candidate& entry : list) {
    if (entry.refused) continue;
    if (is_free(entry.p)) out.push_back(entry.p);
    else entry.refused = true;
  }
  for (const Point& c : sheet.candidates) {
    if (state.refused.count(c)) continue;
    if (is_free(c)) out.push_back(c);
    else state.refused.insert(c);
  }
  probe_ = false;
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

// Fills one sheet of format `f` from `remaining` (instance = part index), in order. BOX: the bounding-box
// candidates of 1.4.0 (the sheet corner, each placed part's right and top corner, its holes' corner and rows).
// SHAPE: first the candidates inside the holes of placed parts, then those and the true-shape candidates.
// LENGTH: as SHAPE, but each turn's lowest-left free spot is scored by the far end of the placed parts it leaves
// (its own right end or the used length so far), then x, then y; the lowest score wins, a tie going to the earlier
// turn (Minimum Length, Abeysooriya, Bennell & Martinez-Sykora 2018).
Filled Engine::fill(size_t f, const std::vector<int>& remaining, Mode mode) {
  PNC_TIME(P_FILL);
  cache_.begin_fill();
  const i64 s = spacing_, e = edge_, m = CANDIDATE_MARGIN;
  const bool own_mode = mode != BOX;
  const bool by_length = mode == LENGTH;
  SheetState sheet(f, keys_, length_[f], width_[f], cell_size(f));
  sheet.candidates.push_back({e + m, e + m});
  std::vector<char> failed(shapes_.size(), 0);
  for (size_t slot = 0; slot < remaining.size(); ++slot) {
    const int part = remaining[slot];
#ifdef PNC_PROFILE
    const uint64_t tests_before = g_prof.n[P_TEST];
#endif
    if (failed[part] || !could_fit(part, f)) {
      failed[part] = 1;
      continue;
    }
    Choice best;
#ifdef PNC_PROFILE
    const auto hf0 = std::chrono::steady_clock::now();
#endif
    if (own_mode && !sheet.holed.empty()) first_in_holes(sheet, part, best);
#ifdef PNC_PROFILE
    g_prof.t[P_HOLES_FIRST] += std::chrono::duration<double>(std::chrono::steady_clock::now() - hf0).count();
#endif
    const bool in_a_hole = best.found;
    bool scored = false;  // LENGTH: the best turn so far
    std::array<i64, 3> score_best{};
    Choice score;
    for (int oi = 0; oi < 4 && !in_a_hole; ++oi) {
      const int ri = turn_at(part, oi);
      if (!allowed_[ri] || shapes_[part].repeat[ri] || barred(part, ri)) continue;
#ifndef PNC_CHECK_ORACLE
      if (sheet.keys[static_cast<size_t>(part) * 4 + static_cast<size_t>(ri)].nowhere) continue;
#endif
      if (by_length) best.found = false;
      scan_turn(sheet, part, ri, mode, scored ? &score_best : nullptr, best);
      if (by_length && best.found) {
        const std::array<i64, 3> turn_score{std::max(best.at.first + shapes_[part].turns[ri].w, sheet.used_end),
                                            best.at.first, best.at.second};
        if (!scored || turn_score < score_best) {
          scored = true;
          score_best = turn_score;
          score.at = best.at;
          score.ri = best.ri;
          score.spot = std::move(best.spot);
        }
      }
    }
    if (by_length && !in_a_hole) {
      best.found = scored;
      best.at = score.at;
      best.ri = score.ri;
      best.spot = std::move(score.spot);
    }
    if (!best.found) {
      PNC_COUNT(P_FAIL_TESTS, g_prof.n[P_TEST] - tests_before);
      PNC_COUNT(P_FAILS, 1);
      failed[part] = 1;
      continue;
    }
    place(sheet, part, best.ri, best.at, std::move(best.spot), slot);
  }
  return std::move(sheet.filled);
}

}  // namespace pnc
