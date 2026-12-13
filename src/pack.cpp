// The sheets of a strategy (nest_engine.hpp): the fill memo, the choice of format and fill per sheet, the
// instances in each strategy's order, the stock strategy, and compute().

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "nest_engine.hpp"
#include "profile.hpp"

namespace pnc {

#ifdef PNC_PROFILE
static const auto g_t0 = std::chrono::steady_clock::now();
#endif

// A fill reads `remaining` as runs of one part each and, per run, places a leading number of instances: all of
// them (the run ran out) or fewer (the next one did not fit, and the part is not tried again on this sheet). So
// the same fill follows for any `remaining` with the same parts in the same order whose runs that ran out have
// the same length, whose other runs are longer than what was placed, and that lacks only parts of which nothing
// was placed and nothing ran out. Consecutive sheets of a large job mostly meet that, so a fill is remembered
// per format and mode and reused, its taken slots moved to the new runs. The output is the same as a new fill's.

// The runs of `remaining`; false when a part has more than one run (not remembered then).
bool Engine::runs_of(const std::vector<int>& remaining, std::vector<Run>& runs) const {
  std::vector<char> seen(shapes_.size(), 0);
  for (size_t slot = 0; slot < remaining.size(); ++slot) {
    const int part = remaining[slot];
    if (!runs.empty() && runs.back().part == part) {
      runs.back().count += 1;
      continue;
    }
    if (seen[part]) return false;
    seen[part] = 1;
    runs.push_back(Run{part, slot, 1});
  }
  return true;
}

Filled Engine::remembered_fill(size_t f, const std::vector<int>& remaining, Mode mode) {
  const bool beam = mode == BEAM || mode == BEAM_ORDERED;
  std::vector<Run> runs;
  if (!runs_of(remaining, runs)) return beam ? Filled{} : fill(f, remaining, mode);
  if (memo_.size() != MODES * in_.formats.size()) memo_.resize(MODES * in_.formats.size());
  auto& memos = memo_[MODES * f + mode];
  std::vector<size_t> to;
  for (auto it = memos.rbegin(); it != memos.rend(); ++it) {
    const Memo& memo = *it;
    if (beam && memo.budget != beam_budget_) continue;
    to.assign(memo.runs.size(), 0);
    size_t k = 0;
    bool same = true;
    for (size_t i = 0; i < memo.runs.size() && same; ++i) {
      const Run& was = memo.runs[i];
      if (k < runs.size() && runs[k].part == was.part) {
        same = memo.ran_out[i] ? runs[k].count == memo.total[i] : runs[k].count > memo.peak[i];
        to[i] = k++;
      } else {
        same = !memo.ran_out[i] && !memo.touched[i];
      }
    }
    if (!same || k != runs.size()) continue;
    PNC_COUNT(P_MEMO_HIT, 1);
    Filled filled = memo.filled;
    for (size_t t = 0; t < memo.at.size(); ++t) {
      filled.taken[t] = runs[to[memo.at[t].first]].start + memo.at[t].second;
    }
    return filled;
  }
  // A beam fill past the search's work is not made (and not remembered: the next calculation step may have work).
  if (beam && work() >= beam_stop_) return Filled{};
#ifdef PNC_PROFILE
  const auto t0 = std::chrono::steady_clock::now();
#endif
  Filled filled = beam ? beam_fill(f, remaining, runs) : fill(f, remaining, mode);
#ifdef PNC_PROFILE
  if (mode == SHAPE) {
    g_prof.n[P_FILL_SHAPE] += 1;
    g_prof.t[P_FILL_SHAPE] += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  }
#endif
  Memo memo;
  memo.runs = runs;
  for (auto& run : memo.runs) run.count = 0;
  for (size_t slot : filled.taken) {
    // The run that holds the slot (a beam fill's slots are not in order).
    size_t r = static_cast<size_t>(std::upper_bound(runs.begin(), runs.end(), slot,
                                                    [](size_t v, const Run& run) { return v < run.start; }) -
                                   runs.begin()) - 1;
    memo.at.emplace_back(r, slot - runs[r].start);
    memo.runs[r].count += 1;
  }
  memo.total.resize(runs.size());
  memo.peak.resize(runs.size());
  memo.touched.resize(runs.size());
  memo.ran_out.resize(runs.size());
  for (size_t i = 0; i < runs.size(); ++i) {
    memo.total[i] = runs[i].count;
    memo.peak[i] = beam ? beam_peak_[i] : memo.runs[i].count;
    memo.touched[i] = beam ? beam_touched_[i] : memo.runs[i].count > 0;
    memo.ran_out[i] = memo.peak[i] == runs[i].count;
  }
  memo.budget = beam ? beam_budget_ : 0;
  memo.filled = filled;
  if (memos.size() == MEMO_PER_FORMAT) memos.erase(memos.begin());
  memos.push_back(std::move(memo));
  return filled;
}

// Fills sheets until every instance is placed, nothing more fits, or `max_sheets` (a format's stock). Each new
// sheet is the allowed format and fill (BOX, then SHAPE and LENGTH when they run) whose trial sheet places the most part area
// per cost, the cost being the sheet's area plus the handling cost of a sheet (`sheet_cost_`; at 0 that is the
// highest utilisation) (tie: the smaller sheet, then the first listed, then BOX). `stock_left`, when given, limits
// each format and is counted down.
void Engine::pack(std::vector<int> remaining, const std::vector<size_t>& allowed, std::vector<i64>* stock_left,
                  size_t max_sheets, std::vector<Filled>& sheets, std::vector<int>& rest) {
  sheets.clear();
  std::vector<char> live(shapes_.size());
  while (!remaining.empty() && sheets.size() < max_sheets) {
    std::fill(live.begin(), live.end(), 0);
    for (int part : remaining) live[part] = 1;
    cache_.set_live(live);
    bool have = false;
    Filled best;
    for (size_t f : allowed) {
      if (stock_left && (*stock_left)[f] == 0) continue;
      if (shape_mode_ && !boxed_ && plain_phase_ && work() / 10 * plain_weight_ >= PNC_TUNE(PLAIN_LIMIT)) {
        cache_.close();
        boxed_ = true;
      }
      Filled trial = remembered_fill(f, remaining, BOX);
      if (shape_mode_ && !cache_.spent()) {
        // The fill that places more large parts; on a tie the one that ends further left (a longer strip for
        // a remnant), then the earlier of box, shape and length.
        auto end = [](const Filled& sheet) {
          i64 x1 = 0;
          for (const auto& p : sheet.placed) x1 = std::max(x1, p.x1);
          return x1;
        };
        for (Mode mode : {SHAPE, LENGTH, beam_}) {
          if (mode == BOX) continue;  // no beam fill in this pass
          Filled other = remembered_fill(f, remaining, mode);
          if (other.weight > trial.weight || (other.weight == trial.weight && end(other) < end(trial))) {
            trial = std::move(other);
          }
        }
      }
      if (trial.placed.empty()) continue;
      if (!have) {
        best = std::move(trial);
        have = true;
        continue;
      }
      const double u = per_cost(trial), bu = per_cost(best);
      if (u > bu || (u == bu && sheet_area(f) < sheet_area(best.format))) best = std::move(trial);
    }
    if (!have) break;
    if (stock_left) (*stock_left)[best.format] -= 1;
    std::vector<char> taken(remaining.size(), 0);
    for (size_t slot : best.taken) taken[slot] = 1;
    std::vector<int> next;
    next.reserve(remaining.size() - best.taken.size());
    for (size_t slot = 0; slot < remaining.size(); ++slot) {
      if (!taken[slot]) next.push_back(remaining[slot]);
    }
    remaining.swap(next);
    sheets.push_back(std::move(best));
  }
  rest = std::move(remaining);
}

// Instances in the strategy's order, and the ones too large for every format.
void Engine::instances(Strategy strategy, std::vector<int>& fits, std::vector<int>& oversized) const {
  std::vector<int> parts(in_.parts.size());
  for (size_t p = 0; p < parts.size(); ++p) parts[p] = static_cast<int>(p);
  if (strategy == PLANNED_START_ORDER) {
    // Earliest planned start first, unplanned last, then largest envelope first; stable on input order.
    std::stable_sort(parts.begin(), parts.end(), [this](int a, int b) {
      const Part &pa = in_.parts[a], &pb = in_.parts[b];
      if (pa.has_planned != pb.has_planned) return pa.has_planned;
      if (pa.has_planned && pa.planned_day != pb.planned_day) return pa.planned_day < pb.planned_day;
      return shapes_[a].outer_area > shapes_[b].outer_area;
    });
  } else if (order_ != 0) {
    // SearchConfig::starts and PNC_CONSTRUCT: the longest side of the bounding box first (1), or the widest narrow side first (2); ties by
    // area, stable on the input order.
    auto key = [this](int p) {
      const Turn& t = shapes_[p].turns[0];
      return order_ == 1 ? std::max(t.w, t.h) : std::min(t.w, t.h);
    };
    std::stable_sort(parts.begin(), parts.end(), [&](int a, int b) {
      if (key(a) != key(b)) return key(a) > key(b);
      return shapes_[a].outer_area > shapes_[b].outer_area;
    });
  } else {
    std::stable_sort(parts.begin(), parts.end(),
                     [this](int a, int b) { return shapes_[a].outer_area > shapes_[b].outer_area; });
  }
  for (int part : parts) {
    bool fit = false;
    for (size_t f = 0; f < in_.formats.size() && !fit; ++f) fit = could_fit(part, f);
    auto& target = fit ? fits : oversized;
    target.insert(target.end(), in_.parts[part].count, part);
  }
}

// `stock`: the best single format that holds everything within its stock, else a mix of stocked formats,
// counting stock down.
void Engine::pack_stock(const std::vector<int>& remaining, std::vector<Filled>& sheets, std::vector<int>& rest) {
  std::vector<size_t> stocked;
  std::vector<i64> left;
  for (size_t f = 0; f < in_.formats.size(); ++f) {
    const i64 stock = in_.formats[f].has_stock ? in_.formats[f].stock_sheets : 0;
    left.push_back(std::max<i64>(stock, 0));
    if (stock > 0) stocked.push_back(f);
  }
  bool have = false;
  double best_u = 0, best_total = 0;
  std::vector<Filled> best;
  for (size_t f : stocked) {
    std::vector<Filled> trial;
    std::vector<int> trial_rest;
    pack(remaining, {f}, nullptr, static_cast<size_t>(left[f]), trial, trial_rest);
    if (!trial_rest.empty()) continue;
    double area = 0;
    for (const auto& s : trial) area += s.area;
    const double total = static_cast<double>(trial.size()) * sheet_area(f);
    // Part area per cost: the sheets' area plus each sheet's handling cost (0: the utilisation).
    const double u = area / (total + sheet_cost_ * static_cast<double>(trial.size()));
    if (!have || u > best_u || (u == best_u && total < best_total)) {
      have = true;
      best_u = u;
      best_total = total;
      best = std::move(trial);
    }
  }
  if (have) {
    sheets = std::move(best);
    rest.clear();
    return;
  }
  pack(remaining, stocked, &left, NO_SHEET_LIMIT, sheets, rest);
}

void Engine::plan(Strategy strategy, const std::vector<int>& remaining, Plan& out) {
  if (strategy == STOCK) {
    pack_stock(remaining, out.sheets, out.rest);
    return;
  }
  std::vector<size_t> all(in_.formats.size());
  for (size_t f = 0; f < all.size(); ++f) all[f] = f;
  pack(remaining, all, nullptr, NO_SHEET_LIMIT, out.sheets, out.rest);
}

i64 Engine::used_end(const Filled& sheet) const {
  i64 x1 = 0;
  for (const auto& p : sheet.placed) x1 = std::max(x1, p.x1);
  return x1;
}

// Whether plan `a` is better than `b`: fewer instances left over, then less material and handling cost (the sum
// over the sheets of area plus the cost of a sheet), then a shorter used length on the last sheet (a larger
// remnant).
bool Engine::better(const Plan& a, const Plan& b) const {
  if (a.rest.size() != b.rest.size()) return a.rest.size() < b.rest.size();
  double ca = 0, cb = 0;
  for (const Filled& sheet : a.sheets) ca += sheet_area(sheet.format) + sheet_cost_;
  for (const Filled& sheet : b.sheets) cb += sheet_area(sheet.format) + sheet_cost_;
  if (ca != cb) return ca < cb;
  if (a.sheets.empty() || b.sheets.empty()) return false;
  return used_end(a.sheets.back()) < used_end(b.sheets.back());
}

// SearchConfig::starts: percent of the search's work for each of several first layouts' brief
// squeeze.
// The starts are tried for inputs of at most this many part types. With few types the layout is a repeated
// pattern that the squeeze cannot change, so which first layout it starts from decides; with four types or more
// the brief squeezes cost the one that counts more than another start gives (measured).
#ifndef PNC_STARTS_TYPES
#define PNC_STARTS_TYPES 3
#endif

// PNC_CONSTRUCT (experiment flag): a bit mask of further first layouts that the search packs, plain and
// with the beam fill, after the drawing's order; each stands when it is better (Engine::better). Bit 0: the
// elongated parts lie lengthwise only (their turns whose height exceeds the width by a quarter are left out); bit
// 1: across only (the turns whose width exceeds the height by a quarter); bit 2: the longest side first (the
// first further order of SearchConfig::starts); bit 3: the widest narrow side first (its second). PNC_CONSTRUCT_BEAM: percent of the
// beam share each layout's beam fill may spend (0: the plain fills only).
#ifndef PNC_CONSTRUCT
#define PNC_CONSTRUCT 0
#endif
#ifndef PNC_CONSTRUCT_BEAM
#define PNC_CONSTRUCT_BEAM 25
#endif
// SearchConfig::load: percent of the search's work for loading the full sheets again before the squeeze
// (Engine::load_sheets, squeeze.cpp; 0: off).
// PNC_LOAD_DUEL (with SearchConfig::load): percent of the work left for each of two brief squeezes, the plan before and
// the loaded one, before the better goes on (0: the loaded plan goes on when Engine::better prefers it).
#ifndef PNC_LOAD_DUEL
#define PNC_LOAD_DUEL 30
#endif
// PNC_LOAD_AREA: LOAD and RELOAD do nothing when the parts' area is at most that percent of the largest sheet (a
// job that may end on one sheet keeps the bytes it has without them; 0: no gate).
#ifndef PNC_LOAD_AREA
#define PNC_LOAD_AREA 0
#endif
// SearchConfig::load_tail: percent of the sheet length; see the load below (0: no gate).
// PNC_RELOAD_ROUNDS: the kept-back work is split into that many rounds, each loading the best plan so far again.
#ifndef PNC_RELOAD_ROUNDS
#define PNC_RELOAD_ROUNDS 1
#endif
// PNC_RELOAD: percent of the work left kept back for loading the full sheets again after the squeeze (below).
#ifndef PNC_RELOAD
#define PNC_RELOAD 0
#endif
// PNC_LOAD_LAST (with SearchConfig::load): after the full sheets were loaded, the squeeze moves the last sheet only.
#ifndef PNC_LOAD_LAST
#define PNC_LOAD_LAST 1
#endif
constexpr int LOAD_LAST = PNC_LOAD_LAST;
// PNC_CONSTRUCT_ONLY (diagnosis): the search ends after its first layouts, before the squeeze.
#ifndef PNC_CONSTRUCT_ONLY
#define PNC_CONSTRUCT_ONLY 0
#endif

// PNC_LOAD_AREA: whether the parts' area is at most that percent of the largest sheet's.
bool Engine::one_sheet_job(Strategy strategy) const {
  if (PNC_LOAD_AREA <= 0) return false;
  double area = 0, largest = 0;
  for (int part : instances_[strategy]) area += shapes_[part].area;
  for (size_t f = 0; f < in_.formats.size(); ++f) largest = std::max(largest, sheet_area(f));
  return area * 100 <= largest * PNC_LOAD_AREA;
}

// Sets the state of further first layout `variant` (barred_, order_); false when it is the default layout.
bool Engine::construct_variant(int variant) {
  barred_.clear();
  order_ = 0;
  if (variant >= 2) {
    order_ = variant - 1;
    return true;
  }
  std::vector<char> bar(keys_, 0);
  bool any = false;
  for (size_t p = 0; p < shapes_.size(); ++p) {
    const Shape& shape = shapes_[p];
    if (!shape.readable) continue;
    std::array<char, 4> out{};
    bool kept = false;
    for (int ri = 0; ri < 4; ++ri) {
      if (!allowed_[ri]) continue;
      const Turn& t = shape.turns[ri];
      out[ri] = variant == 0 ? t.h * 4 > t.w * 5 : t.w * 4 > t.h * 5;
      if (out[ri]) continue;
      for (size_t f = 0; f < length_.size(); ++f) {
        kept = kept || (t.w + 2 * edge_ < length_[f] && t.h + 2 * edge_ < width_[f]);
      }
    }
    if (!kept) continue;  // the part would fit nowhere: it keeps every turn
    for (int ri = 0; ri < 4; ++ri) {
      if (out[ri]) {
        bar[p * 4 + static_cast<size_t>(ri)] = 1;
        any = true;
      }
    }
  }
  if (any) barred_.swap(bar);
  return any;
}

void Engine::plain(Strategy strategy) {
  plain_phase_ = true;
  const uint64_t before = work();
  instances(strategy, instances_[strategy], oversized_[strategy]);
  plan(strategy, instances_[strategy], plans_[strategy]);
  plain_work_[strategy] = work() - before;
#ifdef PNC_PROFILE
  std::fprintf(stderr, "plain %d: work %llu  %.2f s\n", static_cast<int>(strategy),
               static_cast<unsigned long long>(work()),
               std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count());
#endif
}

// The search on one strategy's plan, up to `work_limit` (docs/engine.md, "Search"): the sheets packed again with the beam
// fill as one more fill per sheet, kept when the plan is better; then the squeeze on the plan that stands.
void Engine::improve(Strategy strategy, uint64_t work_limit) {
  plain_phase_ = false;
  Plan& current = plans_[strategy];
  if (!search_ || current.sheets.empty() || work() >= work_limit) return;
  const uint64_t left = work_limit - work();
  const uint64_t share = left / 100 * PNC_TUNE(BEAM_SHARE);
  std::vector<Plan> starts;  // SearchConfig::starts: the other first layouts
  const bool several = config_.starts > 0 && in_.parts.size() <= PNC_STARTS_TYPES;
  // Packing again repeats the plain fills: only when they are a small part of the share.
  if (!cache_.spent() && plain_work_[strategy] * 4 <= share) {
    beam_ = strategy == PLANNED_START_ORDER ? BEAM_ORDERED : BEAM;
    beam_stop_ = work() + share;
    beam_budget_ = std::max<uint64_t>(share / (current.sheets.size() * in_.formats.size()), 1);
    Plan trial;
    plan(strategy, instances_[strategy], trial);
    beam_ = BOX;
#ifdef PNC_PROFILE
    std::fprintf(stderr, "beam %d: work %llu  %.2f s  sheets %zu -> %zu, end %lld -> %lld\n", static_cast<int>(strategy),
                 static_cast<unsigned long long>(work()),
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count(), current.sheets.size(),
                 trial.sheets.size(), static_cast<long long>(used_end(current.sheets.back())),
                 static_cast<long long>(trial.sheets.empty() ? 0 : used_end(trial.sheets.back())));
#endif
    if (better(trial, current)) std::swap(trial, current);
    if (several) starts.push_back(std::move(trial));
  }
  // Once more with the turns in the drawing's order (the order until 1.8.0), plain and with the beam fill: on some
  // inputs that order starts better, and the search then never ends behind it.
  if (!cache_.spent() && nfp_ && plain_work_[strategy] * 4 <= share && work() < work_limit) {
    memo_.clear();
    drawn_order_ = true;
    beam_ = strategy == PLANNED_START_ORDER ? BEAM_ORDERED : BEAM;
    beam_stop_ = work() + share / 2;
    beam_budget_ = std::max<uint64_t>(share / 2 / (current.sheets.size() * in_.formats.size()), 1);
    Plan trial;
    plan(strategy, instances_[strategy], trial);
    beam_ = BOX;
    drawn_order_ = false;
    memo_.clear();
    if (better(trial, current)) std::swap(trial, current);
    if (several) starts.push_back(std::move(trial));
  }
#if PNC_CONSTRUCT
  for (int variant = 0; variant < 4; ++variant) {
    if (!((PNC_CONSTRUCT >> variant) & 1)) continue;
    if (cache_.spent() || !nfp_ || plain_work_[strategy] * 4 > share || work() >= work_limit) break;
    if (!construct_variant(variant)) continue;
    memo_.clear();
    std::vector<int> fits, oversized;
    instances(strategy, fits, oversized);
    const uint64_t beam = share / 100 * PNC_CONSTRUCT_BEAM;
    if (beam > 0) {
      beam_ = strategy == PLANNED_START_ORDER ? BEAM_ORDERED : BEAM;
      beam_stop_ = work() + beam;
      beam_budget_ = std::max<uint64_t>(beam / (current.sheets.size() * in_.formats.size()), 1);
    }
    Plan trial;
    plan(strategy, fits, trial);
    beam_ = BOX;
    barred_.clear();
    order_ = 0;
    memo_.clear();
    PNC_ONLY(std::fprintf(stderr, "construct %d: work %llu  sheets %zu -> %zu, rest %zu -> %zu, end %lld -> %lld\n", variant,
                          static_cast<unsigned long long>(work()), current.sheets.size(), trial.sheets.size(),
                          current.rest.size(), trial.rest.size(), static_cast<long long>(used_end(current.sheets.back())),
                          static_cast<long long>(trial.sheets.empty() ? 0 : used_end(trial.sheets.back()))));
    if (better(trial, current)) std::swap(trial, current);
  }
#endif
  if (several) {
    // Several starts (docs/experiments.md): the plan that stands, the trial plans it was preferred to and
    // two plain plans in other orders are each squeezed with SearchConfig::starts percent of the work left; the best is
    // squeezed on below.
    if (!cache_.spent() && nfp_ && plain_work_[strategy] * 4 <= share && strategy != PLANNED_START_ORDER) {
      for (int order = 1; order <= 2 && work() < work_limit; ++order) {
        memo_.clear();
        order_ = order;
        std::vector<int> fits, oversized;
        instances(strategy, fits, oversized);
        Plan trial;
        plan(strategy, fits, trial);
        order_ = 0;
        memo_.clear();
        starts.push_back(std::move(trial));
      }
    }
    const uint64_t each = work() < work_limit ? (work_limit - work()) / 100 * config_.starts : 0;
    const size_t rest = current.rest.size(), sheets = current.sheets.size();
    squeeze(current, strategy == PLANNED_START_ORDER, std::min(work_limit, work() + each));
    [[maybe_unused]] size_t chosen = 0, tried = 0;
    for (size_t i = 0; i < starts.size(); ++i) {
      Plan& start = starts[i];
      if (start.sheets.empty() || start.rest.size() != rest || start.sheets.size() > sheets) continue;
      ++tried;
      squeeze(start, strategy == PLANNED_START_ORDER, std::min(work_limit, work() + each));
      if (start.sheets.size() < current.sheets.size() ||
          (start.sheets.size() == current.sheets.size() && used_end(start.sheets.back()) < used_end(current.sheets.back()))) {
        current = std::move(start);
        chosen = i + 1;
      }
    }
    PNC_ONLY(std::fprintf(stderr, "starts: %zu tried besides the plan, continued %zu (0 the plan, 1-2 trials, then orders)\n", tried, chosen));
  }
  // SearchConfig::load_tail: a first layout whose last sheet ends before that percent of its length is left to the squeeze,
  // which empties a short last sheet itself (a load there ends on fewer sheets and is dropped, its work lost). With
  // PNC_LOAD_AREA and the sheet count it decides, before any work is spent, whether LOAD and RELOAD run at all.
  [[maybe_unused]] const bool short_tail =
      config_.load_tail > 0 && !current.sheets.empty() &&
      used_end(current.sheets.back()) * 100 < length_[current.sheets.back().format] * config_.load_tail;
  [[maybe_unused]] const bool loadable = strategy != PLANNED_START_ORDER && current.sheets.size() > 1 && !short_tail &&
                                         !one_sheet_job(strategy);
  if (config_.load > 0 && !cache_.spent() && work() < work_limit && strategy != PLANNED_START_ORDER && !one_sheet_job(strategy) &&
      !short_tail) {
    Plan before = current;
    loaded_ = load_sheets(strategy, current, work() + (work_limit - work()) / 100 * config_.load);
    if (loaded_ && PNC_LOAD_DUEL > 0) {
      // The duel: each plan squeezed with PNC_LOAD_DUEL percent of the work left (the loaded one on its last sheet
      // only); the better (fewer sheets, then the shorter last sheet) goes on below.
      const uint64_t each = (work_limit - work()) / 100 * PNC_LOAD_DUEL;
      squeeze(before, false, std::min(work_limit, work() + each));
      squeeze(current, true, std::min(work_limit, work() + each));
      const bool keep = current.sheets.size() < before.sheets.size() ||
                        (current.sheets.size() == before.sheets.size() &&
                         used_end(current.sheets.back()) < used_end(before.sheets.back()));
      PNC_ONLY(std::fprintf(stderr, "duel: product %zu sheets end %lld, loaded %zu sheets end %lld\n", before.sheets.size(),
                            static_cast<long long>(used_end(before.sheets.back())), current.sheets.size(),
                            static_cast<long long>(used_end(current.sheets.back()))));
      if (!keep) {
        current = std::move(before);
        loaded_ = false;
      }
    }
  }
#if PNC_CONSTRUCT_ONLY
  return;  // diagnosis: the first layout the search would squeeze
#endif
#if defined(PNC_RELOAD) && PNC_RELOAD > 0
  // PNC_RELOAD: that percent of the work left is kept back; after the squeeze the full sheets are
  // loaded again (Engine::load_sheets, with half of it) and the new last sheet squeezed alone with the rest; the
  // reloaded plan stands when it has fewer sheets or ends its last sheet further left.
  // The work is kept back only for a first layout that passes the gates (more than one sheet, PNC_LOAD_AREA,
  // SearchConfig::load_tail): every other job gives the squeeze all of it, as without the flag.
  const uint64_t reserve = loadable && work() < work_limit ? (work_limit - work()) / 100 * PNC_RELOAD : 0;
  squeeze(current, strategy == PLANNED_START_ORDER || (PNC_TUNE(LOAD_LAST) && loaded_), work_limit - reserve);
  if (loadable && current.sheets.size() > 1 && !cache_.spent() && work() < work_limit) {
    for (int round = 0; round < PNC_RELOAD_ROUNDS && work() < work_limit; ++round) {
    const uint64_t round_end = work() + (work_limit - work()) / static_cast<uint64_t>(PNC_RELOAD_ROUNDS - round);
    Plan again = current;
    if (load_sheets(strategy, again, work() + (round_end - work()) / 2, false)) {
      squeeze(again, true, round_end);
      PNC_ONLY(std::fprintf(stderr, "reload: %zu sheets end %lld -> %zu sheets end %lld\n", current.sheets.size(),
                            static_cast<long long>(used_end(current.sheets.back())), again.sheets.size(),
                            static_cast<long long>(used_end(again.sheets.back()))));
      if (again.rest.size() == current.rest.size() &&
          (again.sheets.size() < current.sheets.size() ||
           (again.sheets.size() == current.sheets.size() && used_end(again.sheets.back()) < used_end(current.sheets.back())))) {
        current = std::move(again);
      }
    }
    }
  }
#else
  squeeze(current, strategy == PLANNED_START_ORDER || (PNC_TUNE(LOAD_LAST) && loaded_), work_limit);
#endif
  if (PNC_TUNE(COMPACT_PASSES) > 0 && nfp_) compact(current.sheets.back(), work() + PNC_TUNE(COMPACT_WORK));
#ifdef PNC_PROFILE
  std::fprintf(stderr, "improve %d: work %llu of %llu  %.2f s\n", static_cast<int>(strategy),
               static_cast<unsigned long long>(work()), static_cast<unsigned long long>(work_limit),
               std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count());
#endif
}

std::string Engine::json(Strategy strategy, size_t* used_out) const {
  const Plan& p = plans_[strategy];
  std::vector<int> rest = p.rest;
  rest.insert(rest.end(), oversized_[strategy].begin(), oversized_[strategy].end());
  if (used_out) {
    for (const auto& s : p.sheets) used_out[s.format] += 1;
  }
  return result(strategy, p.sheets, rest);
}

Status compute(const Input& input, std::string& json) {
  if (!(input.spacing_mm > 0 && input.spacing_mm <= MAX_SPACING_MM && input.edge_mm >= 0 &&
        input.edge_mm <= MAX_SPACING_MM && (input.rotation_step == 90 || input.rotation_step == 180 ||
        input.rotation_step == 0) && input.remnant_min_mm >= 0 && input.remnant_min_mm <= MAX_REMNANT_MM &&
        input.sheet_cost_m2 >= 0 && input.sheet_cost_m2 <= MAX_SHEET_COST_M2 && input.preset < PRESET_COUNT)) {
    return Status::settings;
  }
  for (const auto& f : input.formats) {
    if (!(f.length_mm > 0 && f.length_mm <= MAX_LENGTH_MM && f.width_mm > 0 && f.width_mm <= MAX_LENGTH_MM)) {
      return Status::format;
    }
  }
  if (!(input.thickness_mm > 0 && input.thickness_mm <= MAX_THICKNESS_MM)) return Status::malformed;
  if (input.has_density && !(input.density_g_cm3 > 0 && input.density_g_cm3 <= MAX_DENSITY_G_CM3)) {
    return Status::malformed;
  }
  // Odd-angle normalisation under the 90 setting (normalise.hpp); other settings pack the input as it is.
  Input turned = input;
  std::vector<normalise::Turn> turns = normalise::run(turned);
  Engine engine(turned, &input, std::move(turns));
  std::vector<size_t> used(input.formats.size(), 0);
  // The plain fills of both strategies first; then the search on each, on the counted work that is left.
  engine.plain(HIGHEST_UTILISATION);
  engine.plain(PLANNED_START_ORDER);
  const uint64_t limit = PNC_TUNE_AS(WORK_LIMIT, engine.preset_work_limit());
  if (engine.searches() && engine.work_now() < limit) {
    const uint64_t now = engine.work_now();
    // With no planned dates the two strategies have the same order and the same plain plan: one search serves both.
    const bool same = engine.same_order(HIGHEST_UTILISATION, PLANNED_START_ORDER);
    engine.improve(HIGHEST_UTILISATION, same ? limit : now + (limit - now) / 100 * FIRST_SHARE);
    if (same) engine.share(HIGHEST_UTILISATION, PLANNED_START_ORDER);
    else engine.improve(PLANNED_START_ORDER, limit);
  }
  json = "[" + engine.json(HIGHEST_UTILISATION, used.data()) + "," + engine.json(PLANNED_START_ORDER);
  // stock only when highest_utilisation needs more sheets of a format than its stock, and some format has stock
  // to run from (unknown stock is not missing stock).
  bool short_of_stock = false, any_stock = false;
  for (size_t f = 0; f < input.formats.size(); ++f) {
    const int64_t stock = input.formats[f].has_stock ? input.formats[f].stock_sheets : 0;
    if (static_cast<int64_t>(used[f]) > stock) short_of_stock = true;
    if (stock > 0) any_stock = true;
  }
  if (short_of_stock && any_stock) {
    engine.plain(STOCK);
    engine.improve(STOCK, limit);
    json += "," + engine.json(STOCK);
  }
  json += "]";
#ifdef PNC_PROFILE
  prof_print();
  std::fprintf(stderr, "work %llu\n", static_cast<unsigned long long>(engine.work_now()));
#endif
  return Status::ok;
}

}  // namespace pnc

// PNC_DIAG_START (diagnosis): the test-only entry dunnock_compute_from, the default search
// from a given first layout. Off: no code.
#ifndef PNC_DIAG_START
#define PNC_DIAG_START 0
#endif
#if PNC_DIAG_START
#include "diag_start.inc"
#endif

