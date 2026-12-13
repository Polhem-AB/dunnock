// The squeeze (1.9.0, nest_engine.hpp): parts move after they are placed. The idea is the separation search of
// Sparrow (MIT, github.com/JeroenGar/sparrow; Gardeyn, Vanden Berghe & Wauters 2025): shorten the layout a little,
// let the parts overlap, and remove the overlap with a guided local search. The code is our own: integers and
// IEEE operations only, a fixed-seed generator, counted work, and the engine's exact test as the only judge.
//
// - What moves: the parts of the last sheet and of as many sheets before it as stay inside SQUEEZE_MAX_ITEMS and
//   the preset's SearchConfig::sq_types (only the last sheet under planned-start order, where a part's sheet is its place in the plan). A
//   part lying in another part's hole moves with that part, which keeps its turn.
// - One step: the last sheet's used length (the far right end of its parts) is cut by a share of itself; parts
//   beyond the new end are moved inside it (or, when they cannot fit, to another sheet). Then the separation: every
//   part that overlaps another is moved, in a shuffled order, to the pose of lowest weighted overlap among its
//   own, sampled poses on the moving sheets (uniform, near itself, and touching another part at a vertex of
//   their no-fit polygon) and what a coordinate descent finds from the best of them. After each round the weight
//   of every pair that still overlaps grows and the others' decay to 1. A round count without a new lowest total
//   overlap ends the try.
// - The overlap of two parts is how deep the moving part's position lies inside the pair's outer no-fit polygon
//   (nfp.hpp: it holds every position where the inflated envelopes share area), 0 outside it; for a pair without
//   one, how deep the inflated bounding boxes overlap. So an overlap of 0 is a position quick_test calls clear.
// - A try counts only when the total overlap is 0 and every sheet that moved is then built again part by part
//   through free_at: the exact test accepts each placement or the try is dropped and the last accepted layout
//   stands. A failed try halves the cut, and at the smallest cut two parts of different types first change places
//   (another neighbourhood for the next try). Every fourth such failure is a kick: the last sheet gets 8 % more
//   length, three pairs change places, and when that comes apart the tries go on from that layout; the best
//   accepted layout (fewest sheets, then the shortest last sheet) is what the squeeze returns; the search ends after LAST_TRIES failed tries in a
//   row at the smallest cut (each draws other samples), or when the work is spent.
// - A sheet whose parts have all moved to other sheets is removed: one sheet fewer.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <utility>
#include <vector>

#include "nest_engine.hpp"
#include "profile.hpp"
#if defined(PNC_DIAG_SEP) && PNC_DIAG_SEP
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>

#include "normalise.hpp"
#endif

namespace pnc {

namespace {
// SearchConfig::samples_global and samples_near, and PNC_SAMPLES_TOUCH: the samples per move
// (Sparrow: 50 uniform, 25 focused).
#ifndef PNC_SAMPLES_TOUCH
#define PNC_SAMPLES_TOUCH 16
#endif
constexpr int SAMPLES_TOUCH = PNC_SAMPLES_TOUCH;
constexpr int REFINED = 2;        // the best poses that take the coordinate descent
constexpr i64 DESCENT_COARSE = 640, DESCENT_END = 40;  // µm: the descent's last steps
#ifndef PNC_STALL
#define PNC_STALL 60
#endif
constexpr int STALL_ROUNDS = PNC_STALL;  // rounds without a new lowest total overlap are a strike
// Patience (Sparrow's rule): a round counts as stalled unless the lowest overlap fell by 2 % or more, and
// a strike period that brought it down by 2 % or more clears the strikes instead of adding one.
#ifndef PNC_PATIENT
#define PNC_PATIENT 0
#endif
constexpr int PATIENT = PNC_PATIENT;
// Exploration (after Sparrow's exploration phase): the first SearchConfig::explore percent of the squeeze's
// work.
// The last sheet is cut by EXPLORE_STEP per ten thousand; a layout that comes apart is accepted and cut again;
// one that does not goes into a pool ordered by the overlap left, and the next try starts from a pool layout
// (the better ones more often) with two large parts swapped and the weights kept. The squeeze does not go back
// to the last valid layout until the phase ends; the cuts that follow start from the best layout.
#ifndef PNC_EXPLORE_STEP
#define PNC_EXPLORE_STEP 10
#endif
// SearchConfig::explore_late: the phase starts at the first failed try at the smallest cut instead of at the start,
// with its share of the work left then: the halving cuts take the loose start, the exploration the stalled layout.
// PNC_RESTART (experiment flag): paths one after another, each until the squeeze gives up (Engine::squeeze).
#ifndef PNC_RESTART
#define PNC_RESTART 0
#endif
// PNC_TRADE (experiment flag): directed trades between the last sheet and the earlier ones (Squeezer::trade).
#ifndef PNC_TRADE
#define PNC_TRADE 0
#endif
// Earlier sheets first (experiment flag PNC_PRE): with more than one sheet, PNC_PRE percent of the squeeze's work goes to the
// sheets before the last, each squeezed alone towards its left end. The room that opens at their right ends is
// where the parts of the last sheet can go when it is cut.
#ifndef PNC_PRE
#define PNC_PRE 0
#endif
constexpr int PRE = PNC_PRE;
// With PNC_PRE: per move, this many samples at the free right end of another sheet (beyond its last part).
constexpr int SAMPLES_END = 6;
// PNC_EXPLORE_AFTER: the failed tries in a row at the smallest cut before the exploration starts (0: by
// SearchConfig::explore_late).
// PNC_FLOOR: the first PNC_FLOOR percent of the squeeze's work are the base search (halving cuts and kicks, no
// exploration), so what follows starts from what the base search reaches with that share; the exploration and
// the persistence take the rest, or start sooner where the base search gives up.
// SearchConfig::extra: after the base search has ended (given up, or spent its work), that percent of that
// search's work more, for the exploration and a squeeze that does not give up, from the base search's best
// layout. The extra work is not counted against the calculation's limit, so what the other strategies get is
// what the base search gives them: the result is the base search's or better. Nothing follows a search that gained nothing.
#ifndef PNC_FLOOR
#define PNC_FLOOR 0
#endif
#ifndef PNC_EXPLORE_AFTER
#define PNC_EXPLORE_AFTER 0
#endif
constexpr i64 EXPLORE_STEP = PNC_EXPLORE_STEP;
constexpr size_t EXPLORE_POOL = 10;
constexpr int STRIKES = 3;        // strikes end a try
constexpr i64 CUT_START = 40;  // per mille of the used length; the smallest cut is SearchConfig::cut_end
constexpr i64 CUT_LEAST = 300;    // µm
constexpr int LAST_TRIES = 12;
[[maybe_unused]] constexpr int TRACE = 0;
constexpr int KICK_EVERY = 4, KICK_SWAPS = 3;  // a kick after every 4 failed tries at the smallest cut
constexpr i64 KICK_GROW = 80, KICK_CUT = 10;  // per mille: the length a kick gives back, and the cut after it
// The pool (after Sparrow's exploration): a try that does not come apart leaves its layout of
// least overlap in a pool of POOL_SIZE; the next POOL_TRIES tries at the same length start from a pool layout
// with two parts swapped and the weights kept, before the squeeze goes back to the last valid layout.
#ifndef PNC_POOL_TRIES
#define PNC_POOL_TRIES 0
#endif
constexpr int POOL_TRIES = PNC_POOL_TRIES, POOL_SIZE = 3;
#ifndef PNC_POOL_SHARE
#define PNC_POOL_SHARE 1000
#endif
constexpr i64 POOL_SHARE = PNC_POOL_SHARE;  // per mille: the pool is used at cuts of at most this share
// Sending: with two or more moving sheets, every SEND_EVERY-th try moves the parts beyond the
// cut to another sheet instead of inwards, so the last sheet empties into the others.
#ifndef PNC_SEND_EVERY
#define PNC_SEND_EVERY 0
#endif
constexpr int SEND_EVERY = PNC_SEND_EVERY;
// Poles (experiment flag PNC_POLES): PNC_POLES > 0 gives every part type at most that many inscribed
// circles (the largest, then each time the largest outside those taken, down to a sixth of the first radius),
// each grown by half the spacing, so a pole lies inside the inflated envelope. A separation then runs in two
// phases: first with the pole depth of a pair (the largest ra + rb - distance over their pole pairs, never more
// than the true penetration), and once no poles overlap, with the no-fit depth as before until no pair overlaps.
// The exact test judges the result as always.
#ifndef PNC_POLES
#define PNC_POLES 0
#endif
constexpr int POLES = PNC_POLES;
// PNC_POLE_AMOUNT 1 (with PNC_POLES): Sparrow's own arrangement instead of the two phases. Whether a pair
// overlaps is decided as before (the position lies inside the outer no-fit polygon); only how much comes from
// the poles: the root of the sum, over the pole pairs, of the smaller radius times the penetration ra + rb -
// distance, a penetration under e continued as e * e / (2 e - penetration) so that it stays positive and falls
// with the distance (e: a hundredth of the larger part's box diagonal).
#ifndef PNC_POLE_AMOUNT
#define PNC_POLE_AMOUNT 0
#endif
constexpr int POLE_AMOUNT = PNC_POLE_AMOUNT;
// PNC_DIVIDE (experiment flag): with two or more moving sheets, the first PNC_DIVIDE
// percent of the squeeze's work is a search over which parts lie on which sheet. A move takes one part of the
// last sheet to an earlier sheet (every second move also takes a smaller part back); the separation then runs
// with every part locked to its sheet, and the move stands when no pair overlaps and the exact test accepts
// every placement. A try may spend at most one DIVIDE_SHARE-th of the phase's work.
// PNC_DIAG_SEP (diagnosis): a test-only C entry, dunnock_diag_separate, runs the
// separation alone from a given layout on a fixed sheet until it comes apart or a wall time passes. Off: no code.
#ifndef PNC_DIAG_SEP
#define PNC_DIAG_SEP 0
#endif
#if PNC_DIAG_SEP
bool diag_late();
#define PNC_DIAG_LATE() diag_late()
#else
#define PNC_DIAG_LATE() false
#endif
#ifndef PNC_DIVIDE
#define PNC_DIVIDE 0
#endif
// SearchConfig::loss: what an overlapping pair costs in the separation, after
// Sparrow's loss. Bit 1: the overlap times sqrt(sqrt(hull area a) * sqrt(hull area b)), so a shallow overlap of two
// large parts costs as much as a deep one of two small ones. Bit 2: the overlap v becomes sqrt(v * v + e * e), e
// PNC_LOSS_EPS per mille of the larger part's box diagonal, so every overlapping pair costs at least about e.
// Whether a pair overlaps is decided as before; 0 stays 0.
#ifndef PNC_LOSS_EPS
#define PNC_LOSS_EPS 10
#endif
constexpr int LOSS_EPS = PNC_LOSS_EPS;
// SearchConfig::loss_exp: with bit 1, the scale is (hull area a * hull area b)^(loss_exp / 8); 2 is Sparrow's.
// PNC_GLS_LO, PNC_GLS_HI, PNC_GLS_DECAY: after a round the weight of an overlapping pair grows
// by GLS_LO + (GLS_HI - GLS_LO) * its overlap / the deepest (tenths), and every weight decays by GLS_DECAY per cent
// towards 1. 12, 20, 95 are the defaults (and Sparrow's).
#ifndef PNC_GLS_LO
#define PNC_GLS_LO 12
#endif
#ifndef PNC_GLS_HI
#define PNC_GLS_HI 20
#endif
#ifndef PNC_GLS_DECAY
#define PNC_GLS_DECAY 95
#endif
constexpr int GLS_LO = PNC_GLS_LO, GLS_HI = PNC_GLS_HI, GLS_DECAY = PNC_GLS_DECAY;
// PNC_ENERGY_WORK: each scored pose also counts PNC_ENERGY_FIXED units plus one per
// PNC_ENERGY_WORK parts on its sheet (the box test against each), work the count left out; 0: not counted (the
// default).
#ifndef PNC_ENERGY_WORK
#define PNC_ENERGY_WORK 0
#endif
constexpr int ENERGY_WORK = PNC_ENERGY_WORK;
#ifndef PNC_ENERGY_FIXED
#define PNC_ENERGY_FIXED 1
#endif
constexpr int ENERGY_FIXED = PNC_ENERGY_FIXED;
constexpr int DIVIDE = PNC_DIVIDE;
// SearchConfig::compress (after Sparrow's compression phase): the last
// that percent of the squeeze's work (with SearchConfig::extra: of the extra phase's). Every try starts from the best layout: the
// last sheet is cut by a small share of its used length, PNC_COMPRESS_FROM per million at the phase's start falling
// evenly with the work spent to PNC_COMPRESS_TO at its end (Sparrow: 500 to 10), at least COMPRESS_LEAST. With
// PNC_COMPRESS_SPLIT the cut is made at a place drawn anew for each try: every part of the last sheet whose middle
// lies right of it moves left by the cut. A try that comes apart and passes the exact test is the new best layout;
// one that does not costs nothing but its work. Nothing is swapped and no weights are kept. 0: off.
#ifndef PNC_COMPRESS_FROM
#define PNC_COMPRESS_FROM 500
#endif
#ifndef PNC_COMPRESS_TO
#define PNC_COMPRESS_TO 10
#endif
#ifndef PNC_COMPRESS_SPLIT
#define PNC_COMPRESS_SPLIT 1
#endif
constexpr int COMPRESS_SPLIT = PNC_COMPRESS_SPLIT;
constexpr i64 COMPRESS_FROM = PNC_COMPRESS_FROM, COMPRESS_TO = PNC_COMPRESS_TO;
constexpr i64 COMPRESS_LEAST = 10;  // um
// PNC_SPLIT (after Sparrow's change of the strip's width): how a cut reaches the parts. Off, only the
// parts beyond the new end move, to the end. Bit 1: before a cut of the search (not a kick), every part of the last
// sheet whose middle lies right of a place drawn for that try moves left by the cut, so each try presses the layout
// together somewhere else. Bit 2: the same for the exploration's cuts, at the middle of the used length (Sparrow's
// exploration); bit 4: at a drawn place instead. Bit 8: only when the plan the squeeze is given has one sheet (in
// the benchmark the shift cost the multi-sheet jobs 0.3 % and gardeyn8 2.1 %). Bit 16 (with bit 1): only in a try that
// follows a failed one, so the first try from a layout is the base cut.
#ifndef PNC_SPLIT
#define PNC_SPLIT 0
#endif
constexpr int SPLIT = PNC_SPLIT;
// PNC_SPLIT_SHARE (with bit 1): the shift only at cuts of at most that many per mille of the used length; a larger
// cut moves the parts beyond the new end alone (jakobs1: its lengths come in steps of 1.3 %, and a large cut that
// shifts half the layout never reached the next one in 15 runs).
#ifndef PNC_SPLIT_SHARE
#define PNC_SPLIT_SHARE 1000
#endif
constexpr i64 SPLIT_SHARE = PNC_SPLIT_SHARE;
// PNC_CUT_STRIKES: the strikes that end a try of the search at a cut above the smallest (not a kick);
// 3 is the default STRIKES. A large cut is a guess: at 1 a guess that does not come apart costs a third.
#ifndef PNC_CUT_STRIKES
#define PNC_CUT_STRIKES 3
#endif
constexpr int CUT_STRIKES = PNC_CUT_STRIKES;
// SearchConfig::swap (after the swap of Sparrow and of PackingSolver's local search):
// what the exploration's swap of two large parts does besides the change of places. Bit 1: each of the two takes the
// other's turn when it may (else the nearest of its own turns), so a swap can turn a part that no longer fits lying.
// Bit 2: every other part whose box centre lies in a swapped part's new place moves to the place that part left, by
// the same shift. Bit 4: only when the plan the squeeze is given has one sheet (in the benchmark bit 2 made the one-sheet jobs
// 0.12 % shorter and the multi-sheet jobs 0.08 % longer). 0: the parts keep their turns and nothing else moves.
// SearchConfig::stagnate: a squeeze of a plan of at most PNC_STAGNATE_SHEETS sheets that has
// found no shorter layout for that percent of its work starts again from the layout it was given, on another stream
// of the generator, with the work that is left (while at least that share is left); the best layout of all the
// starts is kept. At 600 s the runs of one build differ by 1 to 2 % from the stream alone and a run can stand still
// for four fifths of its work (han): a new start is another draw. 0: one start (the default).
#ifndef PNC_STAGNATE_SHEETS
#define PNC_STAGNATE_SHEETS 1
#endif
constexpr int STAGNATE_SHEETS = PNC_STAGNATE_SHEETS;
// PNC_SQ_MANY: the part types on the moving sheets above which a measure counts as half as much work
// again (Squeezer::many_types); 48 is NFP_FINE_TYPES, the default. In the benchmark the 600 s preset's one-sheet jobs of
// 50 to 75 types end after 364 to 479 s where the median job takes 516 s: for them the factor counts too much.
#ifndef PNC_SQ_MANY
#define PNC_SQ_MANY 48
#endif
constexpr size_t SQ_MANY = PNC_SQ_MANY;
constexpr uint64_t DIVIDE_SHARE = 40;
constexpr int POLE_STEPS = 24, POLE_LEVELS = 3;
constexpr int SWAPS = 1;          // after a failed try at the smallest cut, two parts change places first    // tries in a row at the smallest cut before the squeeze ends
}  // namespace

struct Squeezer {
  struct Kid {
    int part, ri;
    i64 dx, dy;
  };
  struct Item {
    int part, ri;
    i64 x, y;
    uint32_t sheet;
    bool fixed;  // its turn stays: it holds parts in its holes
    std::vector<Kid> kids;
  };
  struct Pose {
    int ri;
    i64 x, y;
    uint32_t sheet;
  };
  struct Hit {
    uint32_t a, b;
    double d;
  };

  Engine& E;
  Engine::Plan& plan;
  size_t first = 0;  // the first moving sheet in plan.sheets
  std::vector<Item> items;
  std::vector<std::vector<uint32_t>> on;  // per moving sheet: its items
  std::vector<size_t> format;
  std::vector<i64> end;  // per moving sheet: no part may end right of it
  std::vector<double> weight;
  std::vector<Box> box;  // per item: its turn's bounds where it stands (the first test of every pair)
  std::vector<std::vector<int>> turns;  // per part: its distinct allowed turns, in its order
  std::vector<Hit> hits;
  std::vector<Filled> built;
  // Over NFP_FINE_TYPES part types on the moving sheets the pairs' polygons no longer stay in the processor's
  // cache and a measure takes about half as long again (measured): it counts as that.
  bool many_types = false;
  uint64_t state = 0x853c49e6748fea9bull;
  uint64_t n_moves = 0, n_moved = 0, n_energy = 0, n_depth = 0, n_dist = 0, n_edges = 0, n_rounds = 0, n_pole = 0, n_coarse = 0;  // profile builds

  Squeezer(Engine& engine, Engine::Plan& p) : E(engine), plan(p) {}

  uint64_t next() {
    state += 0x9e3779b97f4a7c15ull;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
  }
  // Uniform in [0, n), n > 0: the high half of a 128-bit product (no division, no rejection).
  uint64_t below(uint64_t n) { return static_cast<uint64_t>((static_cast<unsigned __int128>(next()) * n) >> 64); }
  i64 between(i64 lo, i64 hi) { return lo + static_cast<i64>(below(static_cast<uint64_t>(hi - lo) + 1)); }

  const Turn& turn_of(int part, int ri) const { return E.shapes_[part].turns[ri]; }

  // The items of the moving sheets; false when nothing may move.
  bool build(bool last_only) {
    const size_t sheets = plan.sheets.size();
    std::vector<char> type_seen(E.shapes_.size(), 0);
    size_t types = 0, count = 0;
    first = sheets;
    for (size_t s = sheets; s-- > 0;) {
      std::vector<char> seen = type_seen;
      size_t more_types = 0;
      for (const Placed& p : plan.sheets[s].placed) {
        if (!seen[p.part]) seen[p.part] = 1, ++more_types;
      }
      if (count + plan.sheets[s].placed.size() > SQUEEZE_MAX_ITEMS || types + more_types > E.config_.sq_types) break;
      count += plan.sheets[s].placed.size();
      types += more_types;
      type_seen.swap(seen);
      first = s;
      if (last_only) break;
    }
    if (first == sheets) return false;
    many_types = types > PNC_TUNE(SQ_MANY);
    turns.assign(E.shapes_.size(), {});
    for (size_t p = 0; p < E.shapes_.size(); ++p) {
      for (int oi = 0; oi < 4; ++oi) {
        const int ri = E.shapes_[p].order[oi];
        if (E.shapes_[p].readable && E.allowed_[ri] && !E.shapes_[p].repeat[ri]) turns[p].push_back(ri);
      }
    }
    for (size_t s = first; s < sheets; ++s) {
      const std::vector<Placed>& placed = plan.sheets[s].placed;
      const uint32_t ws = static_cast<uint32_t>(s - first);
      format.push_back(plan.sheets[s].format);
      end.push_back(E.length_[plan.sheets[s].format] - E.edge_ - CANDIDATE_MARGIN);
      on.emplace_back();
      // A part whose inflated box lies in the box of a hole of another part lies in that hole (the layout is
      // valid); the smallest such part is its host.
      std::vector<int> host(placed.size(), -1);
      for (size_t j = 0; j < placed.size(); ++j) {
        i128 host_area = 0;
        for (size_t i = 0; i < placed.size(); ++i) {
          if (i == j || placed[i].turn->holes.empty()) continue;
          for (const Hole& hole : placed[i].turn->holes) {
            const Box& b = placed[j].bounds;
            if (b.x0 < hole.bounds.x0 + placed[i].x || b.y0 < hole.bounds.y0 + placed[i].y ||
                b.x1 > hole.bounds.x1 + placed[i].x || b.y1 > hole.bounds.y1 + placed[i].y) {
              continue;
            }
            const Box& o = placed[i].bounds;
            const i128 area = static_cast<i128>(o.x1 - o.x0) * (o.y1 - o.y0);
            if (host[j] < 0 || area < host_area) host[j] = static_cast<int>(i), host_area = area;
          }
        }
      }
      std::vector<int> item_of(placed.size(), -1);
      for (size_t j = 0; j < placed.size(); ++j) {
        const Placed& p = placed[j];
        if (host[j] < 0) {
          item_of[j] = static_cast<int>(items.size());
          on.back().push_back(static_cast<uint32_t>(items.size()));
          items.push_back(Item{p.part, p.ri, p.x, p.y, ws, false, {}});
          continue;
        }
        size_t root = static_cast<size_t>(host[j]);
        for (size_t guard = 0; host[root] >= 0 && guard < placed.size(); ++guard) root = static_cast<size_t>(host[root]);
        if (item_of[root] < 0) return false;  // a host placed after its part: not a layout of the fills
        Item& item = items[static_cast<size_t>(item_of[root])];
        item.fixed = true;
        item.kids.push_back(Kid{p.part, p.ri, p.x - item.x, p.y - item.y});
      }
    }
    make_loss();
    weight.assign(items.size() * items.size(), 1.0);
    box.resize(items.size());
    for (uint32_t i = 0; i < items.size(); ++i) set_box(i);
    return !items.empty();
  }

  void set_box(uint32_t i) {
    const Item& item = items[i];
    const Box& b = turn_of(item.part, item.ri).bounds;
    box[i] = Box{b.x0 + item.x, b.y0 + item.y, b.x1 + item.x, b.y1 + item.y};
  }

  // The cache a pair is measured with: the fine one (SearchConfig::fine) once the pair has been taken into it, which it
  // is on first asking while the fine sums are within their budget; a pair stays where it first went.
  bool fine_on = false;
  uint64_t fine_limit = 0;
  std::vector<char> fine_pair;  // per (fixed key, moving key): 0 not asked, 1 fine, 2 the calculation's
  NfpCache& cache_for(size_t fixed, size_t moving) {
    if (!fine_on) return E.cache_;
    const size_t keys = E.shapes_.size() * 4;
    char& state = fine_pair[fixed * keys + moving];
    if (state == 0) state = E.fine_cache_.work() < fine_limit ? 1 : 2;
    return state == 1 ? E.fine_cache_ : E.cache_;
  }

  // The poles of every part type on the moving sheets, per (part, turn) key, made once per calculation.
  void make_poles() {
    if (E.poles_.empty()) E.poles_.resize(E.shapes_.size() * 4);
    if (E.poles_made_.empty()) E.poles_made_.assign(E.shapes_.size(), 0);
    for (const Item& item : items) {
      const size_t part = static_cast<size_t>(item.part);
      if (E.poles_made_[part]) continue;
      E.poles_made_[part] = 1;
      const Shape& shape = E.shapes_[part];
      Path64 path = path_of(shape.points);
      Indexed index;
      index_paths(Paths64{path}, index, false);
      const Box b = bounds_of(Paths64{path});
      struct Disc {
        i64 x, y;
        double r;
      };
      std::vector<Disc> discs;
      auto clearance = [&](i64 x, i64 y) {
        bool on_edge = false;
        if (winding_of(index, x, y, on_edge) == 0 || on_edge) return -1.0;
        double d = std::numeric_limits<double>::max();
        for (const Disc& c : discs) {
          const double dx = static_cast<double>(x - c.x), dy = static_cast<double>(y - c.y);
          d = std::min(d, std::sqrt(dx * dx + dy * dy) - c.r);
          if (d <= 0) return -1.0;
        }
        for (const auto& [p, q] : index.edges) d = std::min(d, segment_distance(Point64(x, y), p, q));
        return d;
      };
      for (int k = 0; k < PNC_TUNE(POLES); ++k) {
        double best = 0;
        Point at{0, 0};
        i64 x0 = b.x0, y0 = b.y0, w = b.x1 - b.x0, h = b.y1 - b.y0;
        for (int level = 0; level < POLE_LEVELS; ++level) {
          for (int i = 0; i <= POLE_STEPS; ++i) {
            for (int j = 0; j <= POLE_STEPS; ++j) {
              const i64 x = x0 + w * i / POLE_STEPS, y = y0 + h * j / POLE_STEPS;
              const double d = clearance(x, y);
              if (d > best) best = d, at = {x, y};
            }
          }
          w = std::max<i64>(w / 6, 1);
          h = std::max<i64>(h / 6, 1);
          x0 = at.first - w / 2;
          y0 = at.second - h / 2;
        }
        E.work_ += static_cast<uint64_t>(POLE_LEVELS * (POLE_STEPS + 1) * (POLE_STEPS + 1)) * (index.edges.size() + discs.size()) / 8;
        const double r = std::floor(best) - 2.0;
        if (!(r > 0) || (!discs.empty() && r * 6 < discs[0].r)) break;
        discs.push_back(Disc{at.first, at.second, r});
      }
      const double grow = static_cast<double>(E.spacing_ / 2);
      for (int ri = 0; ri < 4; ++ri) {
        std::vector<Engine::Pole>& out = E.poles_[part * 4 + static_cast<size_t>(ri)];
        const Point low = shape.turns[ri].low;
        for (const Disc& c : discs) {
          const Point t = sub(turned_point({c.x, c.y}, ROTATIONS[ri]), low);
          out.push_back(Engine::Pole{static_cast<double>(t.first), static_cast<double>(t.second), c.r + grow});
        }
      }
    }
  }

  // The pole depth of the part at turn `ri` and (x, y) against item `j`; -1 when one of them has no poles.
  double pole_depth(int part, int ri, i64 x, i64 y, const Item& o) {
    const std::vector<Engine::Pole>& mine = E.poles_[static_cast<size_t>(part) * 4 + static_cast<size_t>(ri)];
    const std::vector<Engine::Pole>& theirs = E.poles_[static_cast<size_t>(o.part) * 4 + static_cast<size_t>(o.ri)];
    if (mine.empty() || theirs.empty()) return -1;
    E.work_ += 1 + mine.size() * theirs.size() / 8;
    PNC_ONLY(++n_pole);
    const double ox = static_cast<double>(x - o.x), oy = static_cast<double>(y - o.y);
    double best = 0;
    for (const Engine::Pole& a : mine) {
      const double ax = a.x + ox, ay = a.y + oy;
      for (const Engine::Pole& b : theirs) {
        const double dx = ax - b.x, dy = ay - b.y, sum = a.r + b.r;
        const double square = dx * dx + dy * dy;
        if (square < sum * sum) best = std::max(best, sum - std::sqrt(square));
      }
    }
    return best > 0 ? std::max(best, 1.0) : 0;
  }
  bool coarse = false;  // the separation's first phase: pairs are measured by their poles
  bool amount = false;  // PNC_POLE_AMOUNT: the amount of an overlap comes from the poles

  // PNC_POLE_AMOUNT: how much the part at turn `ri` and (x, y) overlaps item `o`, given that it does; -1 when one
  // of them has no poles.
  double pole_amount(int part, int ri, i64 x, i64 y, const Item& o) {
    const std::vector<Engine::Pole>& mine = E.poles_[static_cast<size_t>(part) * 4 + static_cast<size_t>(ri)];
    const std::vector<Engine::Pole>& theirs = E.poles_[static_cast<size_t>(o.part) * 4 + static_cast<size_t>(o.ri)];
    if (mine.empty() || theirs.empty()) return -1;
    E.work_ += 1 + mine.size() * theirs.size() / 6;
    PNC_ONLY(++n_pole);
    const Turn& t = turn_of(part, ri);
    const Turn& u = turn_of(o.part, o.ri);
    const double wa = static_cast<double>(t.w), ha = static_cast<double>(t.h);
    const double wb = static_cast<double>(u.w), hb = static_cast<double>(u.h);
    const double e = std::sqrt(std::max(wa * wa + ha * ha, wb * wb + hb * hb)) / 100.0;
    const double ox = static_cast<double>(x - o.x), oy = static_cast<double>(y - o.y);
    double sum = 0;
    for (const Engine::Pole& a : mine) {
      const double ax = a.x + ox, ay = a.y + oy;
      for (const Engine::Pole& b : theirs) {
        const double dx = ax - b.x, dy = ay - b.y;
        const double pd = a.r + b.r - std::sqrt(dx * dx + dy * dy);
        sum += (pd >= e ? pd : e * e / (2 * e - pd)) * std::min(a.r, b.r);
      }
    }
    return std::max(std::sqrt(sum), 1.0);
  }

  // SearchConfig::loss: per part type, the fourth root of its convex hull's area (mm²) and its box diagonal (µm).
  std::vector<double> loss_q, loss_diag;
  int loss = 0;
  double loss_eps = 0;
  void make_loss() {
    loss = PNC_TUNE_AS(LOSS, E.config_.loss);
    loss_eps = PNC_TUNE(LOSS_EPS) / 1000.0;
    if (!loss || !loss_q.empty()) return;
    loss_q.assign(E.shapes_.size(), 1.0);
    loss_diag.assign(E.shapes_.size(), 0.0);
    for (size_t p = 0; p < E.shapes_.size(); ++p) {
      std::vector<std::pair<i64, i64>> pts = E.shapes_[p].points;
      if (pts.size() < 3) continue;
      std::sort(pts.begin(), pts.end());
      pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
      auto cross = [](const std::pair<i64, i64>& o, const std::pair<i64, i64>& a, const std::pair<i64, i64>& b) {
        return static_cast<double>(a.first - o.first) * static_cast<double>(b.second - o.second) -
               static_cast<double>(a.second - o.second) * static_cast<double>(b.first - o.first);
      };
      std::vector<std::pair<i64, i64>> hull(2 * pts.size());
      size_t k = 0;
      for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0) --k;
        hull[k++] = pts[i];
      }
      for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0) --k;
        hull[k++] = pts[i];
      }
      hull.resize(k > 0 ? k - 1 : 0);
      double twice = 0;
      for (size_t i = 0; i < hull.size(); ++i) {
        const auto& a = hull[i];
        const auto& b = hull[(i + 1) % hull.size()];
        twice += static_cast<double>(a.first) * static_cast<double>(b.second) -
                 static_cast<double>(b.first) * static_cast<double>(a.second);
      }
      const double mm2 = std::abs(twice) / 2.0 / 1e6;
      const int exp8 = PNC_TUNE_AS(LOSS_EXP, E.config_.loss_exp);
      // m^(exp8 / 8) with sqrt and * only, which are correctly rounded everywhere, so the bytes do not depend on
      // the platform's libm (pow, used here before, rounds about 1 input in 727 differently in glibc and MinGW).
      const double m = std::max(mm2, 1.0);
      if (exp8 == 2) {
        loss_q[p] = std::sqrt(std::sqrt(m));
      } else {
        const double root8 = std::sqrt(std::sqrt(std::sqrt(m)));
        double q = 1.0;
        for (int i = 0; i < exp8; ++i) q *= root8;
        loss_q[p] = q;
      }
      const Turn& t = E.shapes_[p].turns[0];
      loss_diag[p] = std::sqrt(static_cast<double>(t.w) * t.w + static_cast<double>(t.h) * t.h);
    }
  }
  // The cost of the overlap `d` of a part of type `a` and one of type `b` (SearchConfig::loss); 0 stays 0.
  double cost(double d, int a, int b) const {
    if (!loss || d <= 0) return d;
    if (loss & 2) {
      const double e = loss_eps * std::max(loss_diag[static_cast<size_t>(a)], loss_diag[static_cast<size_t>(b)]);
      d = std::sqrt(d * d + e * e);
    }
    if (loss & 1) d *= loss_q[static_cast<size_t>(a)] * loss_q[static_cast<size_t>(b)];
    return d;
  }
  double depth(int part, int ri, i64 x, i64 y, uint32_t j) {
    const double d = depth_raw(part, ri, x, y, j);
    return loss != 0 ? cost(d, part, items[j].part) : d;
  }

  // How deep the part at turn `ri` and (x, y) overlaps item `j` (file comment); 0: clear of it.
  double depth_raw(int part, int ri, i64 x, i64 y, uint32_t j) {
    const Item& o = items[j];
    const Turn& t = turn_of(part, ri);
    const Turn& u = turn_of(o.part, o.ri);
    const i64 ox0 = std::max(t.bounds.x0 + x, u.bounds.x0 + o.x), ox1 = std::min(t.bounds.x1 + x, u.bounds.x1 + o.x);
    const i64 oy0 = std::max(t.bounds.y0 + y, u.bounds.y0 + o.y), oy1 = std::min(t.bounds.y1 + y, u.bounds.y1 + o.y);
    if (ox0 >= ox1 || oy0 >= oy1) return 0;
    if (coarse) {
      const double d = pole_depth(part, ri, x, y, o);
      if (d >= 0) return d;
    }
    E.work_ += many_types ? 5 : 3;
    PNC_ONLY(++n_depth);
    NfpCache& cache = cache_for(static_cast<size_t>(o.part) * 4 + static_cast<size_t>(o.ri),
                                static_cast<size_t>(part) * 4 + static_cast<size_t>(ri));
    const PlacedNfp& ref = cache.pair_of(static_cast<size_t>(o.part) * 4 + static_cast<size_t>(o.ri),
                                        static_cast<size_t>(part) * 4 + static_cast<size_t>(ri));
    if (!ref.base) return static_cast<double>(std::min(ox1 - ox0, oy1 - oy0));
    const NfpBase& base = cache.tested(ref);
    const Point rel = ref.to_base({x - o.x, y - o.y});
    bool on_edge = false;
    if (winding_of(base.outer, rel.first, rel.second, on_edge) == 0 && !on_edge) return 0;
    if (amount) {
      const double d = pole_amount(part, ri, x, y, o);
      if (d >= 0) return d;
    }
    PNC_ONLY(++n_dist);
    PNC_ONLY(n_edges += base.outer.edges.size());
    // The least distance to an edge: segment_distance's arithmetic per edge, with one square root for the least
    // square instead of one per edge (the root is monotonic and correctly rounded: the same value), and the
    // edges' vectors and squared lengths kept with the polygon.
    const auto& edges = base.outer.edges;
    constexpr size_t EDGE_GROUP = 8;
    if (base.edge_len.size() != edges.size()) {
      NfpBase& kept = const_cast<NfpBase&>(base);
      kept.edge_dx.resize(edges.size());
      kept.edge_dy.resize(edges.size());
      kept.edge_len.resize(edges.size());
      kept.edge_box.assign((edges.size() + EDGE_GROUP - 1) / EDGE_GROUP * 4, 0.0);
      for (size_t k = 0; k < edges.size(); ++k) {
        const double dx = static_cast<double>(edges[k].second.x - edges[k].first.x);
        const double dy = static_cast<double>(edges[k].second.y - edges[k].first.y);
        kept.edge_dx[k] = dx;
        kept.edge_dy[k] = dy;
        kept.edge_len[k] = dx * dx + dy * dy;
        double* box = &kept.edge_box[k / EDGE_GROUP * 4];
        const double ax = static_cast<double>(edges[k].first.x), ay = static_cast<double>(edges[k].first.y);
        const double bx = static_cast<double>(edges[k].second.x), by = static_cast<double>(edges[k].second.y);
        if (k % EDGE_GROUP == 0) box[0] = box[2] = ax, box[1] = box[3] = ay;
        box[0] = std::min({box[0], ax, bx});
        box[1] = std::min({box[1], ay, by});
        box[2] = std::max({box[2], ax, bx});
        box[3] = std::max({box[3], ay, by});
      }
    }
    size_t visited = 0;
    double least = std::numeric_limits<double>::max();
    const double* edx = base.edge_dx.data();
    const double* edy = base.edge_dy.data();
    const double* elen = base.edge_len.data();
    const double rx = static_cast<double>(rel.first), ry = static_cast<double>(rel.second);
    auto scan = [&](size_t g) {
      const size_t end = std::min(edges.size(), (g + 1) * EDGE_GROUP);
      visited += end - g * EDGE_GROUP;
      for (size_t k = g * EDGE_GROUP; k < end; ++k) {
        const double dx = edx[k], dy = edy[k], len = elen[k];
        const double px = static_cast<double>(rel.first - edges[k].first.x), py = static_cast<double>(rel.second - edges[k].first.y);
        const double t = len > 0 ? std::clamp((px * dx + py * dy) / len, 0.0, 1.0) : 0.0;
        const double qx = px - t * dx, qy = py - t * dy;
        least = std::min(least, qx * qx + qy * qy);
      }
    };
    // A group whose box is farther than the least square found holds no nearer edge: it is skipped. The group
    // with the nearest box goes first; the margin keeps a rounding of the box distance from hiding an edge, so
    // the least is the one over all edges.
    const size_t groups = base.edge_box.size() / 4;
    auto box_square = [&](size_t g) {
      const double* box = &base.edge_box[g * 4];
      const double bx = std::max({box[0] - rx, 0.0, rx - box[2]}), by = std::max({box[1] - ry, 0.0, ry - box[3]});
      return bx * bx + by * by;
    };
    size_t first = 0;
    double nearest = std::numeric_limits<double>::max();
    for (size_t g = 0; g < groups; ++g) {
      const double b = box_square(g);
      if (b < nearest) nearest = b, first = g;
    }
    if (groups) scan(first);
    for (size_t g = 0; g < groups; ++g) {
      if (g != first && box_square(g) * 0.999999 - 1.0 <= least) scan(g);
    }
    const double d = std::sqrt(least);
    if (E.config_.dist_work) {
      // Counted as done: the edges scanned and a box test per group.
      const size_t counted = E.config_.dist_work == 2 ? visited + 2 * groups + 6 : visited + groups / 2;
      E.work_ += many_types ? counted / 4 + 2 : counted / 6 + 1;
    } else {
      E.work_ += many_types ? base.outer.edges.size() / 4 + 2 : base.outer.edges.size() / 6 + 1;
    }
    return std::max(d, 1.0);
  }

  // The weighted overlap of item `i` as the part at (ri, x, y) on sheet `s`; stops once it reaches `bound`.
  double energy(uint32_t i, int ri, i64 x, i64 y, uint32_t s, double bound) {
    double sum = 0;
    PNC_ONLY(++n_energy);
    if (ENERGY_WORK > 0) E.work_ += ENERGY_FIXED + on[s].size() / static_cast<size_t>(ENERGY_WORK > 0 ? ENERGY_WORK : 1);
    const int part = items[i].part;
    const Box& tb = turn_of(part, ri).bounds;
    const Box mine{tb.x0 + x, tb.y0 + y, tb.x1 + x, tb.y1 + y};
    for (uint32_t j : on[s]) {
      if (j == i || !overlaps(mine, box[j])) continue;  // depth's own first test, on the kept boxes
      const double d = depth(part, ri, x, y, j);
      if (d > 0) {
        sum += d * weight[static_cast<size_t>(i) * items.size() + j];
        if (sum >= bound) return sum;
      }
    }
    return sum;
  }

  // The positions the part at turn `ri` may take on sheet `s`; false when it does not fit.
  bool range(int part, int ri, uint32_t s, i64& x0, i64& x1, i64& y0, i64& y1) const {
    const Turn& t = turn_of(part, ri);
    x0 = y0 = E.edge_ + CANDIDATE_MARGIN;
    x1 = end[s] - t.w;
    y1 = E.width_[format[s]] - E.edge_ - CANDIDATE_MARGIN - t.h;
    return x0 <= x1 && y0 <= y1;
  }

  void put(uint32_t i, const Pose& pose) {
    Item& item = items[i];
    if (item.sheet != pose.sheet) {
      std::vector<uint32_t>& from = on[item.sheet];
      from.erase(std::find(from.begin(), from.end(), i));
      std::vector<uint32_t>& to = on[pose.sheet];
      to.insert(std::lower_bound(to.begin(), to.end(), i), i);
      item.sheet = pose.sheet;
    }
    item.ri = pose.ri;
    item.x = pose.x;
    item.y = pose.y;
    set_box(i);
  }

  // Moves item `i` to the pose of lowest weighted overlap found; false when none is lower than its own.
  bool move(uint32_t i) {
    const Item item = items[i];
    const double own = energy(i, item.ri, item.x, item.y, item.sheet, std::numeric_limits<double>::max());
    if (own == 0) return false;
    PNC_ONLY(++n_moves);
    struct Scored {
      double e;
      Pose pose;
    };
    Scored best[REFINED];
    for (auto& b : best) b = Scored{own, Pose{item.ri, item.x, item.y, item.sheet}};
    int have = 1;
    auto before = [](const Scored& a, const Scored& b) {
      if (a.e != b.e) return a.e < b.e;
      if (a.pose.sheet != b.pose.sheet) return a.pose.sheet < b.pose.sheet;
      if (a.pose.x != b.pose.x) return a.pose.x < b.pose.x;
      if (a.pose.y != b.pose.y) return a.pose.y < b.pose.y;
      return a.pose.ri < b.pose.ri;
    };
    auto offer = [&](const Pose& pose) {
      const double bound = best[have - 1].e;
      Scored s{energy(i, pose.ri, pose.x, pose.y, pose.sheet, have == REFINED ? bound : std::numeric_limits<double>::max()), pose};
      if (have == REFINED && !before(s, best[have - 1])) return;
      if (have < REFINED) ++have;
      int k = have - 1;
      while (k > 0 && before(s, best[k - 1])) best[k] = best[k - 1], --k;
      best[k] = s;
    };
    const std::vector<int>& my_turns = turns[item.part];
    auto any_turn = [&]() { return item.fixed ? item.ri : my_turns[below(my_turns.size())]; };
    i64 x0, x1, y0, y1;
    for (int k = 0; k < PNC_TUNE_AS(SAMPLES_GLOBAL, E.config_.samples_global); ++k) {
      const uint32_t s = locked ? item.sheet : static_cast<uint32_t>(below(on.size()));
      const int ri = any_turn();
      if (!range(item.part, ri, s, x0, x1, y0, y1)) continue;
      offer(Pose{ri, between(x0, x1), between(y0, y1), s});
    }
    for (int k = 0; k < (PNC_TUNE(PRE) > 0 && on.size() > 1 && !locked ? PNC_TUNE(SAMPLES_END) : 0); ++k) {
      const uint32_t s = static_cast<uint32_t>(below(on.size()));
      if (s == item.sheet || s >= tail.size()) continue;
      const int ri = any_turn();
      if (!range(item.part, ri, s, x0, x1, y0, y1)) continue;
      const i64 from = std::min(std::max(x0, tail[s] + E.spacing_), x1);
      offer(Pose{ri, between(from, x1), between(y0, y1), s});
    }
    for (int k = 0; k < PNC_TUNE_AS(SAMPLES_NEAR, E.config_.samples_near); ++k) {
      const int ri = k % 3 == 2 ? any_turn() : item.ri;
      if (!range(item.part, ri, item.sheet, x0, x1, y0, y1)) continue;
      const Turn& t = turn_of(item.part, ri);
      const i64 reach = std::max<i64>(std::max(t.w, t.h) >> (k % 4), 1000);
      const i64 x = std::clamp(item.x + between(-reach, reach), x0, x1);
      const i64 y = std::clamp(item.y + between(-reach, reach), y0, y1);
      offer(Pose{ri, x, y, item.sheet});
    }
    for (int k = 0; k < PNC_TUNE(SAMPLES_TOUCH); ++k) {
      // Touching a part of its own sheet (three in four) or of any moving sheet.
      const uint32_t s = k % 4 == 3 && !locked ? static_cast<uint32_t>(below(on.size())) : item.sheet;
      if (on[s].empty()) continue;
      const uint32_t j = on[s][below(on[s].size())];
      if (j == i) continue;
      const int ri = any_turn();
      if (!range(item.part, ri, s, x0, x1, y0, y1)) continue;
      const Item& o = items[j];
      const PlacedNfp& ref = E.cache_.pair_of(static_cast<size_t>(o.part) * 4 + static_cast<size_t>(o.ri),
                                             static_cast<size_t>(item.part) * 4 + static_cast<size_t>(ri));
      if (!ref.base || ref.points.empty()) continue;
      const Point& v = ref.points[below(ref.points.size())];
      const i64 x = o.x + v.first, y = o.y + v.second;
      if (x < x0 || x > x1 || y < y0 || y > y1) continue;
      offer(Pose{ri, x, y, s});
    }
    // Coordinate descent from the best poses: the better of the four neighbours at the step, else half the step;
    // down to DESCENT_COARSE for each, then to DESCENT_END for the best of them.
    auto descend = [&](Scored& at, i64 step, i64 last) {
      if (!range(item.part, at.pose.ri, at.pose.sheet, x0, x1, y0, y1)) return step;
      while (step >= last && at.e > 0) {
        Scored lowest = at;
        for (int dir = 0; dir < 4; ++dir) {
          Pose pose = at.pose;
          (dir < 2 ? pose.x : pose.y) += dir % 2 ? step : -step;
          if (pose.x < x0 || pose.x > x1 || pose.y < y0 || pose.y > y1) continue;
          const Scored s{energy(i, pose.ri, pose.x, pose.y, pose.sheet, lowest.e), pose};
          if (s.e < lowest.e) lowest = s;
        }
        if (lowest.e < at.e) at = lowest;
        else step /= 2;
      }
      return step;
    };
    Scored winner = best[0];
    i64 winner_step = 0;
    for (int b = 0; b < have; ++b) {
      Scored at = best[b];
      const Turn& t = turn_of(item.part, at.pose.ri);
      const i64 step = descend(at, std::max(t.w, t.h) / 8, DESCENT_COARSE);
      if (b == 0 || before(at, winner)) winner = at, winner_step = step;
    }
    descend(winner, std::min(winner_step, DESCENT_COARSE), DESCENT_END);
    if (!(winner.e < own)) return false;
    put(i, winner.pose);
    PNC_ONLY(++n_moved);
    return true;
  }

  // Every overlapping pair of the moving sheets, into `hits`; the total overlap.
  std::vector<i64> tail;  // per moving sheet: the right end of its parts, as of the last collect()
  double collect() {
    tail.resize(on.size());
    for (uint32_t s = 0; s < on.size(); ++s) tail[s] = used(s);
    hits.clear();
    double total = 0;
    for (const auto& list : on) {
      for (size_t a = 0; a < list.size(); ++a) {
        const Item& item = items[list[a]];
        const Box& mine = box[list[a]];
        for (size_t b = a + 1; b < list.size(); ++b) {
          if (!overlaps(mine, box[list[b]])) continue;
          const double d = depth(item.part, item.ri, item.x, item.y, list[b]);
          if (d > 0) {
            hits.push_back(Hit{list[a], list[b], d});
            total += d;
          }
        }
      }
    }
    return total;
  }

  std::vector<Pose> poses() const {
    std::vector<Pose> out;
    out.reserve(items.size());
    for (const Item& item : items) out.push_back(Pose{item.ri, item.x, item.y, item.sheet});
    return out;
  }
  void restore(const std::vector<Pose>& saved) {
    for (uint32_t i = 0; i < items.size(); ++i) put(i, saved[i]);
  }

  // The separation: true when no pair overlaps any more.
  double left = 0;  // after a failed separation: the least total overlap it reached; the layout is that one
  int strike_limit = 0;  // PNC_CUT_STRIKES: the strikes that end the next separations (0: STRIKES)
  bool separate(uint64_t work_limit, bool keep_weights = false) {
    if (!keep_weights) std::fill(weight.begin(), weight.end(), 1.0);
    const size_t n = items.size();
    double lowest = std::numeric_limits<double>::max();
    std::vector<Pose> at_lowest;
    std::vector<uint32_t> order;
    std::vector<char> marked(n, 0);
    double period = std::numeric_limits<double>::max();  // the lowest overlap when the strike period began
    amount = PNC_TUNE(POLES) > 0 && PNC_TUNE(POLE_AMOUNT) != 0;
    coarse = PNC_TUNE(POLES) > 0 && !amount;
    if (coarse || amount) make_poles();
    for (int stalled = 0, strikes = 0;;) {
      double total = collect();
      PNC_ONLY(++n_rounds);
      PNC_ONLY(n_coarse += coarse);
      if (hits.empty() && coarse) {
        // No poles overlap: the second phase, on the no-fit depth, with the weights as they are.
        coarse = false;
        lowest = period = std::numeric_limits<double>::max();
        stalled = strikes = 0;
        total = collect();
      }
      if (hits.empty()) {
        left = 0;
        return true;
      }
      const bool patient = PNC_TUNE(PATIENT) != 0;
      bool stall = true;
      if (total < lowest) {
        stall = patient && !(total < lowest * 0.98);
        lowest = total;
        at_lowest = poses();
        if (!stall) stalled = 0;
      }
      if (period > lowest && period == std::numeric_limits<double>::max()) period = lowest;
      if (stall && ++stalled >= PNC_TUNE(STALL_ROUNDS)) {
        // A strike: back to the lowest total overlap of this try, with the weights as they are.
        restore(at_lowest);
        const bool gained = patient && lowest < period * 0.98;
        period = lowest;
        if (gained) strikes = 0;
        else if (++strikes >= (strike_limit > 0 ? strike_limit : PNC_TUNE(STRIKES))) {
          left = lowest;
          coarse = false;
          return false;
        }
        stalled = 0;
        continue;
      }
      if (E.work() >= work_limit || PNC_DIAG_LATE()) {
        restore(at_lowest);
        left = lowest;
        coarse = false;
        return false;
      }
      double deepest = 0;
      for (const Hit& h : hits) deepest = std::max(deepest, h.d);
      const int g_lo = PNC_TUNE(GLS_LO), g_hi = PNC_TUNE(GLS_HI), g_decay = PNC_TUNE(GLS_DECAY);
      const bool gls_product = g_lo == 12 && g_hi == 20 && g_decay == 95;
      const double lo = gls_product ? 1.2 : g_lo / 10.0, span = gls_product ? 0.8 : (g_hi - g_lo) / 10.0;
      const double decay = gls_product ? 0.95 : g_decay / 100.0;
      for (double& w : weight) w = std::max(1.0, w * decay);
      order.clear();
      std::fill(marked.begin(), marked.end(), 0);
      for (const Hit& h : hits) {
        const double grow = (lo + span * (h.d / deepest)) / decay;
        weight[h.a * n + h.b] *= grow;
        weight[h.b * n + h.a] *= grow;
        for (uint32_t i : {h.a, h.b}) {
          if (!marked[i]) marked[i] = 1, order.push_back(i);
        }
      }
      E.work_ += n * n / 128;
      std::sort(order.begin(), order.end());
      for (size_t k = order.size(); k > 1; --k) std::swap(order[k - 1], order[below(k)]);
      for (uint32_t i : order) move(i);
    }
  }

  // The far right end of the parts of moving sheet `s`.
  i64 used(uint32_t s) const {
    i64 x1 = 0;
    for (uint32_t i : on[s]) x1 = std::max(x1, items[i].x + turn_of(items[i].part, items[i].ri).w);
    return x1;
  }

  // The last sheet may end at `target`: its parts beyond it move inside, or to another sheet when no turn of
  // theirs fits; false when a part has nowhere to go.
  bool cut(i64 target, bool send = false) {
    const uint32_t last = static_cast<uint32_t>(on.size() - 1);
    end[last] = target;
    const std::vector<uint32_t> list = on[last];
    for (uint32_t i : list) {
      const Item& item = items[i];
      const Turn& t = turn_of(item.part, item.ri);
      if (item.x + t.w <= target) continue;
      i64 x0, x1, y0, y1;
      bool sent = false;
      for (int tries = 0; send && tries < 16 && !sent && last > 0; ++tries) {
        const uint32_t s = static_cast<uint32_t>(below(last));
        const int ri = item.fixed ? item.ri : turns[item.part][below(turns[item.part].size())];
        if (!range(item.part, ri, s, x0, x1, y0, y1)) continue;
        put(i, Pose{ri, between(x0, x1), between(y0, y1), s});
        sent = true;
      }
      if (sent) continue;
      if (range(item.part, item.ri, last, x0, x1, y0, y1)) {
        put(i, Pose{item.ri, x1, std::clamp(item.y, y0, y1), last});
        continue;
      }
      bool placed = false;
      for (int ri : turns[item.part]) {
        if (placed || item.fixed || !range(item.part, ri, last, x0, x1, y0, y1)) continue;
        put(i, Pose{ri, between(x0, x1), between(y0, y1), last});
        placed = true;
      }
      for (int tries = 0; tries < 16 && !placed && last > 0; ++tries) {
        const uint32_t s = static_cast<uint32_t>(below(last));
        const int ri = item.fixed ? item.ri : turns[item.part][below(turns[item.part].size())];
        if (!range(item.part, ri, s, x0, x1, y0, y1)) continue;
        put(i, Pose{ri, between(x0, x1), between(y0, y1), s});
        placed = true;
      }
      if (!placed) return false;
    }
    return true;
  }

  // PNC_COMPRESS_SPLIT: every part of the last sheet whose middle lies right of `split` moves left by `delta`.
  void shift(i64 split, i64 delta) {
    const uint32_t last = static_cast<uint32_t>(on.size() - 1);
    const i64 x0 = E.edge_ + CANDIDATE_MARGIN;
    for (uint32_t i : on[last]) {
      const Item& item = items[i];
      if (item.x + turn_of(item.part, item.ri).w / 2 <= split) continue;
      put(i, Pose{item.ri, std::max(item.x - delta, x0), item.y, last});
    }
  }

  // Two parts of different types change places (centre on centre, turns kept): after a failed try at the smallest
  // cut the next try starts from another neighbourhood. False when no such pair fits.
  // Two large parts of different types change places: large is a part among those that hold the first three
  // quarters of the area when the parts are ordered by area.
  std::vector<uint32_t> large;
  bool swap_large() {
    if (large.empty()) {
      std::vector<uint32_t> by(items.size());
      double total = 0;
      for (uint32_t i = 0; i < items.size(); ++i) by[i] = i, total += E.shapes_[items[i].part].area;
      std::stable_sort(by.begin(), by.end(), [&](uint32_t a, uint32_t b) {
        return E.shapes_[items[a].part].area > E.shapes_[items[b].part].area;
      });
      double sum = 0, cutoff = 0;
      for (uint32_t i : by) {
        sum += E.shapes_[items[i].part].area;
        cutoff = E.shapes_[items[i].part].area;
        if (sum > total * 0.75) break;
      }
      for (uint32_t i = 0; i < items.size(); ++i) {
        if (E.shapes_[items[i].part].area >= cutoff) large.push_back(i);
      }
    }
    const uint32_t n = static_cast<uint32_t>(large.size());
    const int swap_bits = (PNC_TUNE_AS(SWAP, E.config_.swap) & 4) && plan.sheets.size() != 1 ? 0 : PNC_TUNE_AS(SWAP, E.config_.swap) & 3;
    for (int tries = 0; tries < 8 && n > 1; ++tries) {
      const uint32_t a = large[below(n)], b = large[below(n)];
      if (items[a].part == items[b].part) continue;
      const Item ia = items[a], ib = items[b];
      const Turn &ta = turn_of(ia.part, ia.ri), &tb = turn_of(ib.part, ib.ri);
      i64 x0, x1, y0, y1;
      if (swap_bits) {
        // SearchConfig::swap: the turns change too (bit 1), and the parts under the new places move away (bit 2).
        const int ra = swap_bits & 1 ? turn_like(ia, ib.ri) : ia.ri, rb = swap_bits & 1 ? turn_like(ib, ia.ri) : ib.ri;
        const Turn &na = turn_of(ia.part, ra), &nb = turn_of(ib.part, rb);
        if (!range(ia.part, ra, ib.sheet, x0, x1, y0, y1)) continue;
        const Pose pa{ra, std::clamp(ib.x + (tb.w - na.w) / 2, x0, x1), std::clamp(ib.y + (tb.h - na.h) / 2, y0, y1), ib.sheet};
        if (!range(ib.part, rb, ia.sheet, x0, x1, y0, y1)) continue;
        const Pose pb{rb, std::clamp(ia.x + (ta.w - nb.w) / 2, x0, x1), std::clamp(ia.y + (ta.h - nb.h) / 2, y0, y1), ia.sheet};
        std::vector<std::pair<uint32_t, Pose>> moved;
        if (swap_bits & 2) {
          auto covered = [&](uint32_t mover, const Item& was, const Turn& was_turn, const Pose& now, const Turn& now_turn) {
            const i64 tx = was.x + was_turn.w / 2 - (now.x + now_turn.w / 2), ty = was.y + was_turn.h / 2 - (now.y + now_turn.h / 2);
            for (uint32_t j : on[now.sheet]) {
              if (j == a || j == b || j == mover) continue;
              const Item& o = items[j];
              const i64 cx = (box[j].x0 + box[j].x1) / 2 - now.x, cy = (box[j].y0 + box[j].y1) / 2 - now.y;
              if (cx < now_turn.bounds.x0 || cx > now_turn.bounds.x1 || cy < now_turn.bounds.y0 || cy > now_turn.bounds.y1) continue;
              E.work_ += 1 + now_turn.index.edges.size() / 16;
              bool on_edge = false;
              if (winding_of(now_turn.index, cx, cy, on_edge) == 0 && !on_edge) continue;
              i64 jx0, jx1, jy0, jy1;
              if (!range(o.part, o.ri, was.sheet, jx0, jx1, jy0, jy1)) continue;
              moved.push_back({j, Pose{o.ri, std::clamp(o.x + tx, jx0, jx1), std::clamp(o.y + ty, jy0, jy1), was.sheet}});
            }
          };
          covered(a, ia, ta, pa, na);
          covered(b, ib, tb, pb, nb);
        }
        put(a, pa);
        put(b, pb);
        for (const auto& [j, pose] : moved) put(j, pose);
        return true;
      }
      if (!range(ia.part, ia.ri, ib.sheet, x0, x1, y0, y1)) continue;
      const Pose pa{ia.ri, std::clamp(ib.x + (tb.w - ta.w) / 2, x0, x1), std::clamp(ib.y + (tb.h - ta.h) / 2, y0, y1), ib.sheet};
      if (!range(ib.part, ib.ri, ia.sheet, x0, x1, y0, y1)) continue;
      const Pose pb{ib.ri, std::clamp(ia.x + (ta.w - tb.w) / 2, x0, x1), std::clamp(ia.y + (ta.h - tb.h) / 2, y0, y1), ia.sheet};
      put(a, pa);
      put(b, pb);
      return true;
    }
    return swap_two();
  }

  // SearchConfig::swap bit 1: the turn `item` takes in the place of a part that lay at turn `want`: that turn when the part
  // may take it, else of its own turns the nearest (a half turn before a quarter turn), the earlier at a tie.
  int turn_like(const Item& item, int want) const {
    if (item.fixed) return item.ri;
    int best = item.ri, best_cost = 9;
    for (int ri : turns[item.part]) {
      const int d = (ri - want + 4) % 4;
      const int cost = d == 0 ? 0 : d == 2 ? 1 : 2;
      if (cost < best_cost) best = ri, best_cost = cost;
    }
    return best;
  }

  // PNC_TRADE: with more than one moving sheet, a part of the last sheet (the larger of two drawn)
  // changes places with a smaller part of an earlier sheet: of eight drawn, the one that leaves the last sheet
  // the most area while the earlier sheet's free area can take the difference. False when no draw serves.
  bool trade() {
    if (on.size() < 2) return false;
    const uint32_t last = static_cast<uint32_t>(on.size() - 1);
    if (on[last].empty() || items.size() == on[last].size()) return false;
    auto area = [&](uint32_t i) { return E.shapes_[items[i].part].area; };
    uint32_t a = on[last][below(on[last].size())];
    const uint32_t a2 = on[last][below(on[last].size())];
    if (area(a2) > area(a)) a = a2;
    std::vector<double> room(last, -1);  // per earlier sheet: its area less its parts', found when asked
    auto free_of = [&](uint32_t sheet) {
      if (room[sheet] < 0) {
        double parts = 0;
        for (uint32_t i : on[sheet]) {
          parts += area(i);
          for (const Kid& kid : items[i].kids) parts += E.shapes_[kid.part].area;
        }
        // areas are in mm², lengths in µm
        room[sheet] = std::max(0.0, static_cast<double>(E.length_[format[sheet]]) / 1000.0 * (static_cast<double>(E.width_[format[sheet]]) / 1000.0) - parts);
      }
      return room[sheet];
    };
    const Item ia = items[a];
    const Turn& ta = turn_of(ia.part, ia.ri);
    bool found = false;
    uint32_t b = 0;
    Pose pa{}, pb{};
    double gain = 0;
    for (int draws = 0; draws < 8; ++draws) {
      E.work_ += 1;
      const uint32_t c = static_cast<uint32_t>(below(items.size()));
      const Item& ic = items[c];
      if (ic.sheet == last || ic.part == ia.part) continue;
      const double d = area(a) - area(c);
      if (!(d > gain) || d > free_of(ic.sheet)) continue;
      const Turn& tc = turn_of(ic.part, ic.ri);
      i64 x0, x1, y0, y1;
      if (!range(ia.part, ia.ri, ic.sheet, x0, x1, y0, y1)) continue;
      const Pose to_c{ia.ri, std::clamp(ic.x + (tc.w - ta.w) / 2, x0, x1), std::clamp(ic.y + (tc.h - ta.h) / 2, y0, y1), ic.sheet};
      if (!range(ic.part, ic.ri, last, x0, x1, y0, y1)) continue;
      pb = Pose{ic.ri, std::clamp(ia.x + (ta.w - tc.w) / 2, x0, x1), std::clamp(ia.y + (ta.h - tc.h) / 2, y0, y1), last};
      pa = to_c;
      b = c;
      gain = d;
      found = true;
    }
    PNC_ONLY(if (PNC_TUNE(TRACE)) std::fprintf(stderr, "  trade %s gain %.0f mm2\n", found ? "made" : "none", gain));
    if (!found) return false;
    put(a, pa);
    put(b, pb);
    return true;
  }

  // PNC_DIVIDE: a part of the last sheet goes to an earlier sheet, and on every second move a smaller part of
  // another type on that sheet takes its place. False when the draw does not fit.
  bool locked = false;  // a part's samples stay on its own sheet
  bool division_move() {
    if (on.size() < 2) return false;
    const uint32_t last = static_cast<uint32_t>(on.size() - 1);
    E.work_ += 16;
    const uint32_t a = on[last][below(on[last].size())];
    const uint32_t s = static_cast<uint32_t>(below(last));
    const Item ia = items[a];
    const int ri = ia.fixed ? ia.ri : turns[ia.part][below(turns[ia.part].size())];
    const bool trade = (next() & 1) != 0;
    i64 x0, x1, y0, y1;
    if (!range(ia.part, ri, s, x0, x1, y0, y1)) return false;
    const Pose to{ri, between(x0, x1), between(y0, y1), s};
    if (trade && !on[s].empty()) {
      const uint32_t b = on[s][below(on[s].size())];
      const Item ib = items[b];
      if (ib.part != ia.part && E.shapes_[ib.part].area < E.shapes_[ia.part].area &&
          range(ib.part, ib.ri, last, x0, x1, y0, y1)) {
        const Turn &ta = turn_of(ia.part, ia.ri), &tb = turn_of(ib.part, ib.ri);
        put(b, Pose{ib.ri, std::clamp(ia.x + (ta.w - tb.w) / 2, x0, x1), std::clamp(ia.y + (ta.h - tb.h) / 2, y0, y1), last});
      }
    }
    put(a, to);
    return true;
  }

  bool swap_two() {
    const uint32_t n = static_cast<uint32_t>(items.size());
    for (int tries = 0; tries < 8 && n > 1; ++tries) {
      const uint32_t a = static_cast<uint32_t>(below(n)), b = static_cast<uint32_t>(below(n));
      if (items[a].part == items[b].part) continue;
      const Item ia = items[a], ib = items[b];
      const Turn &ta = turn_of(ia.part, ia.ri), &tb = turn_of(ib.part, ib.ri);
      i64 x0, x1, y0, y1;
      if (!range(ia.part, ia.ri, ib.sheet, x0, x1, y0, y1)) continue;
      const Pose pa{ia.ri, std::clamp(ib.x + (tb.w - ta.w) / 2, x0, x1), std::clamp(ib.y + (tb.h - ta.h) / 2, y0, y1), ib.sheet};
      if (!range(ib.part, ib.ri, ia.sheet, x0, x1, y0, y1)) continue;
      const Pose pb{ib.ri, std::clamp(ia.x + (ta.w - tb.w) / 2, x0, x1), std::clamp(ia.y + (ta.h - tb.h) / 2, y0, y1), ia.sheet};
      put(a, pa);
      put(b, pb);
      return true;
    }
    return false;
  }

#if PNC_DIAG_SEP
  static int32_t diag(const uint8_t* input, int64_t size, const double* poses, int64_t n, double seconds,
                      uint64_t seed, char** result);
#endif
  // The moving sheets built again through the exact test, into `built`; false when it refuses a placement.
  bool rebuild() {
    built.clear();
    for (uint32_t s = 0; s < on.size(); ++s) {
      const size_t f = format[s];
      Filled filled;
      filled.format = f;
      Grid grid(E.length_[f], E.width_[f], E.cell_size(f));
      auto add = [&](int part, int ri, i64 x, i64 y) {
        const Turn& turn = turn_of(part, ri);
        Placed spot{};
        uint32_t hint = UINT32_MAX;
        if (!E.free_at(filled.placed, grid, f, static_cast<size_t>(part) * 4 + static_cast<size_t>(ri), turn, x, y, spot, hint)) {
          return false;
        }
        spot.part = part;
        spot.rotation = ROTATIONS[ri];
        spot.ri = ri;
        spot.turn = &turn;
        grid.add(static_cast<uint32_t>(filled.placed.size()), spot.bounds);
        filled.placed.push_back(std::move(spot));
        const double a = E.shapes_[part].area;
        filled.area += a;
        filled.weight += a * std::sqrt(a);
        return true;
      };
      for (uint32_t i : on[s]) {
        const Item& item = items[i];
        if (!add(item.part, item.ri, item.x, item.y)) return false;
        for (const Kid& kid : item.kids) {
          if (!add(kid.part, kid.ri, item.x + kid.dx, item.y + kid.dy)) return false;
        }
      }
      built.push_back(std::move(filled));
    }
    return true;
  }
};

// SearchConfig::load: before the squeeze, the full sheets are loaded again, largest part first.
// For each sheet but the last: the parts not yet on a loaded sheet are packed by the plain fills; their first sheet
// keeps its parts of at least PNC_LOAD_KEEP percent of its largest part's area, and every other part of the pool is
// offered to it, largest first: the part goes where the squeeze's sampled poses find the least overlap, and the
// separation runs on that sheet alone (its end fixed) with PNC_LOAD_TRY million units; the part stays when no pair
// overlaps and the exact test accepts every placement, else the sheet stands as it was and that part type is not
// offered again until another part has gone in. The new plan (the loaded sheets, then the plain fills of what is
// left) stands when it is better (Engine::better). SearchConfig::load (read in Engine::improve, pack.cpp): percent
// of the search's work for it (0: off).
#ifndef PNC_LOAD_KEEP
#define PNC_LOAD_KEEP 30
#endif
#ifndef PNC_LOAD_TRY
#define PNC_LOAD_TRY 4
#endif
// PNC_LOAD_FLOOR: parts smaller than that percent of the sheet's largest part are not offered: they stay for the
// later sheets, where they fill around the large parts (0: every part is offered).
#ifndef PNC_LOAD_FLOOR
#define PNC_LOAD_FLOOR 0
#endif
// PNC_LOAD_SAME: the loaded plan must have as many sheets as the plan it replaces (a load that ends on fewer sheets
// costs the work of a squeeze that finds those sheets itself).
#ifndef PNC_LOAD_SAME
#define PNC_LOAD_SAME 1
#endif

bool Engine::load_one(Filled& sheet, std::vector<int>& pool, uint64_t work_limit) {
  const size_t f = sheet.format;
  double largest = 0;
  for (const Placed& p : sheet.placed) largest = std::max(largest, shapes_[p.part].area);
  Filled kept;
  kept.format = f;
  for (Placed& p : sheet.placed) {
    if (shapes_[p.part].area * 100 >= largest * PNC_LOAD_KEEP) {
      kept.area += shapes_[p.part].area;
      kept.placed.push_back(std::move(p));
    } else {
      pool.push_back(p.part);
    }
  }
  std::stable_sort(pool.begin(), pool.end(), [this](int a, int b) { return shapes_[a].area > shapes_[b].area; });
  const double room = static_cast<double>(length_[f] - 2 * edge_) * static_cast<double>(width_[f] - 2 * edge_);
  std::vector<char> refused(shapes_.size(), 0);
  std::vector<int> left;
  bool any = false;
  for (size_t k = 0; k < pool.size(); ++k) {
    const int part = pool[k];
    if (work() >= work_limit || refused[part] || kept.area + shapes_[part].area > room || !could_fit(part, f) ||
        shapes_[part].area * 100 < largest * PNC_LOAD_FLOOR) {
      left.push_back(part);
      continue;
    }
    // The part at the sheet's middle in its first allowed turn; the squeeze's move takes it to its least overlap.
    int ri = -1;
    for (int oi = 0; oi < 4 && ri < 0; ++oi) {
      const int r = shapes_[part].order[oi];
      const Turn& t = shapes_[part].turns[r];
      if (allowed_[r] && !shapes_[part].repeat[r] && t.w + 2 * edge_ < length_[f] && t.h + 2 * edge_ < width_[f]) ri = r;
    }
    if (ri < 0) {
      left.push_back(part);
      continue;
    }
    const Turn& turn = shapes_[part].turns[ri];
    Placed spot{};
    spot.part = part;
    spot.ri = ri;
    spot.rotation = ROTATIONS[ri];
    spot.x = (length_[f] - turn.w) / 2;
    spot.y = (width_[f] - turn.h) / 2;
    spot.x1 = spot.x + turn.w;
    spot.turn = &turn;
    spot.bounds = Box{turn.bounds.x0 + spot.x, turn.bounds.y0 + spot.y, turn.bounds.x1 + spot.x, turn.bounds.y1 + spot.y};
    Plan one;
    one.sheets.push_back(kept);
    one.sheets.back().placed.push_back(spot);
    Squeezer q(*this, one);
    bool in = false;
    if (q.build(true)) {
      for (uint32_t i = 0; i < q.items.size(); ++i) {
        if (q.items[i].part == part && q.items[i].x == spot.x && q.items[i].y == spot.y) {
          q.move(i);
          break;
        }
      }
      in = q.separate(std::min<uint64_t>(work_limit, work() + static_cast<uint64_t>(PNC_LOAD_TRY) * 1000000ull)) && q.rebuild();
    }
    if (!in) {
      refused[part] = 1;
      left.push_back(part);
      continue;
    }
    const double area = kept.area + shapes_[part].area;
    kept = std::move(q.built[0]);
    kept.area = area;
    std::fill(refused.begin(), refused.end(), 0);
    any = true;
  }
  kept.taken.clear();
  sheet = std::move(kept);
  pool.swap(left);
  return any;
}

bool Engine::load_sheets(Strategy strategy, Plan& plan, uint64_t work_limit, bool gate) {
  if (plan.sheets.size() < 2 || !nfp_) return false;
  std::vector<size_t> count(shapes_.size(), 0);
  for (const Filled& sheet : plan.sheets) {
    for (const Placed& p : sheet.placed) count[p.part] += 1;
  }
  // The pool in the strategy's order.
  std::vector<int> pool;
  for (int part : instances_[strategy]) {
    if (count[part] > 0) {
      count[part] -= 1;
      pool.push_back(part);
    }
  }
  std::vector<size_t> all(in_.formats.size());
  for (size_t f = 0; f < all.size(); ++f) all[f] = f;
  Plan trial;
  trial.rest = plan.rest;
  [[maybe_unused]] size_t loaded = 0;
  while (!pool.empty()) {
    std::vector<Filled> sheets;
    std::vector<int> rest;
    memo_.clear();
    pack(pool, all, nullptr, NO_SHEET_LIMIT, sheets, rest);
    memo_.clear();
    if (!rest.empty() || sheets.empty()) return false;  // cannot happen: every part was on a sheet
    // PNC_LOAD_SAME: a load that would end on fewer sheets stops (the squeeze finds those itself).
    if (PNC_LOAD_SAME && trial.sheets.size() + sheets.size() < plan.sheets.size()) return false;
    if (sheets.size() == 1 || work() >= work_limit) {
      for (Filled& sheet : sheets) trial.sheets.push_back(std::move(sheet));
      break;
    }
    Filled first = std::move(sheets[0]);
    std::vector<char> on_first(pool.size(), 0);
    for (size_t slot : first.taken) on_first[slot] = 1;
    std::vector<int> others;
    for (size_t slot = 0; slot < pool.size(); ++slot) {
      if (!on_first[slot]) others.push_back(pool[slot]);
    }
    load_one(first, others, work_limit);
    ++loaded;
    trial.sheets.push_back(std::move(first));
    // What is left, in the strategy's order again.
    std::vector<size_t> want(shapes_.size(), 0);
    for (int part : others) want[part] += 1;
    pool.clear();
    for (int part : instances_[strategy]) {
      if (want[part] > 0) {
        want[part] -= 1;
        pool.push_back(part);
      }
    }
  }
  PNC_ONLY(std::fprintf(stderr, "load: %zu sheets loaded, work %llu, sheets %zu -> %zu, end %lld -> %lld\n", loaded,
                        static_cast<unsigned long long>(work()), plan.sheets.size(), trial.sheets.size(),
                        static_cast<long long>(used_end(plan.sheets.back())),
                        static_cast<long long>(trial.sheets.empty() ? 0 : used_end(trial.sheets.back()))));
  if (trial.sheets.empty() || (gate && !better(trial, plan))) return false;
  if (PNC_LOAD_SAME && trial.sheets.size() != plan.sheets.size()) return false;
  std::swap(trial, plan);
  return true;
}

// PNC_PATHS: the squeeze's work is split evenly over that many paths from the same layout. A path differs from
// the others in its generator's stream alone (path 0 has the default stream), so the run stays one fixed sequence of
// counted work; the best layout of the paths (fewest sheets, then the shortest last sheet) is taken.
bool Engine::squeeze(Plan& plan, bool last_sheet_only, uint64_t work_limit) {
  const bool stagnate = PNC_TUNE_AS(STAGNATE, config_.stagnate) > 0 && plan.sheets.size() <= static_cast<size_t>(PNC_TUNE(STAGNATE_SHEETS));
  if ((PNC_PATHS <= 1 && !PNC_RESTART && !stagnate) || alone_) return squeeze_path(plan, last_sheet_only, work_limit);
  const bool restart = PNC_RESTART || stagnate;
  // With SearchConfig::compress the starts share one compression, of the best layout of them all, after the last start.
  uint64_t tail = 0;
  if (stagnate && work() < work_limit) {
    if (PNC_TUNE_AS(COMPRESS, config_.compress) > 0 && !config_.extra) {
      tail = (work_limit - work()) / 100 * static_cast<uint64_t>(PNC_TUNE_AS(COMPRESS, config_.compress));
      work_limit -= tail;
      squeeze_mode_ = 1;
    }
    stale_work_ = (work_limit - work()) / 100 * static_cast<uint64_t>(PNC_TUNE_AS(STAGNATE, config_.stagnate));
  }
  Plan best;
  bool any = false;
  // PNC_RESTART: instead of an even split, each path has all the work that is left and ends where the squeeze
  // gives up; the next path starts from the first layout again, until the work is spent (at most 64 paths, and
  // none after a path that used under a hundredth of the work).
  const int paths = restart ? 64 : PNC_PATHS;
  const uint64_t least = (work_limit - work()) / 100;
  for (int p = 0; p < paths && work() < work_limit; ++p) {
    path_ = static_cast<uint64_t>(p);
    Plan one = plan;
    const uint64_t from = work();
    const uint64_t end = restart ? work_limit : from + (work_limit - from) / static_cast<uint64_t>(paths - p);
    const bool gained = squeeze_path(one, last_sheet_only, end);
    PNC_ONLY(if (stagnate) std::fprintf(stderr, "  start %d: %s, end %lld, work %llu\n", p, gained ? "gained" : "nothing",
                                        static_cast<long long>(used_end(one.sheets.back())), static_cast<unsigned long long>(work())));
    if (restart && work() - from < least) p = paths;
    if (!gained) continue;
    if (!any || one.sheets.size() < best.sheets.size() ||
        (one.sheets.size() == best.sheets.size() && used_end(one.sheets.back()) < used_end(best.sheets.back()))) {
      best = std::move(one);
      any = true;
    }
  }
  path_ = 0;
  stale_work_ = 0;
  if (tail > 0 && any) {
    squeeze_mode_ = 2;
    Plan one = best;
    if (squeeze_path(one, last_sheet_only, work_limit + tail)) best = std::move(one);
  }
  squeeze_mode_ = 0;
  if (any) plan = std::move(best);
  return any;
}

bool Engine::squeeze_path(Plan& plan, bool last_sheet_only, uint64_t work_limit) {
  if (plan.sheets.empty() || cache_.spent() || work() >= work_limit) return false;
  bool packed_earlier = false;
  if (PNC_TUNE(PRE) > 0 && !last_sheet_only && plan.sheets.size() > 1 && !alone_) {
    const size_t before = plan.sheets.size() - 1;
    const uint64_t each = (work_limit - work()) / 100 * static_cast<uint64_t>(PNC_TUNE(PRE)) / before;
    alone_ = true;
    for (size_t s = 0; s < before && work() < work_limit; ++s) {
      if (plan.sheets[s].placed.size() > SQUEEZE_MAX_ITEMS) continue;
      Plan one;
      one.sheets.push_back(plan.sheets[s]);
      if (squeeze(one, true, std::min(work_limit, work() + each)) && one.sheets.size() == 1) {
        plan.sheets[s] = std::move(one.sheets[0]);
        packed_earlier = true;
        PNC_ONLY(std::fprintf(stderr, "  earlier sheet %zu ends at %lld, work %llu\n", s, static_cast<long long>(used_end(plan.sheets[s])), static_cast<unsigned long long>(work())));
      }
    }
    alone_ = false;
  }
  Squeezer q(*this, plan);
  q.state += path_ * 0xbf58476d1ce4e5b9ull;  // PNC_PATHS: path 0 keeps the default stream
  // The input's seed (0: the stream as it is).
  const uint64_t seed = PNC_TUNE_AS(SEED, config_.seed);
  if (seed != 0) q.state += seed * 0x2545f4914f6cdd1dull;
  if (!q.build(last_sheet_only)) return false;
  bool improved = false;
  bool after_fail = false;  // PNC_SPLIT bit 16: the search's last try did not come apart
  const int split_bits = (PNC_TUNE(SPLIT) & 8) && plan.sheets.size() != 1 ? 0 : PNC_TUNE(SPLIT);
  // The best layout accepted so far (fewest moving sheets, then the shortest last sheet) and the layout the tries
  // start from, which after a kick is not the best one.
  std::vector<Filled> accepted;
  size_t best_sheets = q.on.size();
  i64 best_length = q.used(static_cast<uint32_t>(q.on.size() - 1));
  std::vector<Squeezer::Pose> held = q.poses();
  std::vector<i64> held_end = q.end;
  int failed = 0;  // tries in a row at the smallest cut that did not come apart
  int tries = 0;
  std::vector<Squeezer::Pose> best_poses = held;
  std::vector<i64> best_end = held_end;
  bool explored = false;
  bool gave_up = false;
  // SearchConfig::stagnate: this start ends when it has gained, then found nothing for stale_work_ units, and that much is left.
  uint64_t last_gain = work();
  const uint64_t path_end = work_limit;
  auto stale = [&]() {
    return stale_work_ > 0 && improved && work() - last_gain > stale_work_ && work() + stale_work_ <= path_end;
  };
  const uint64_t floor_end = work() + (work_limit - work()) / 100 * PNC_FLOOR;
  auto explore = [&]() {
    explored = true;
    const uint64_t start = work();
    const uint64_t explore_limit = start + (work_limit - start) / 100 * static_cast<uint64_t>(PNC_TUNE_AS(EXPLORE, config_.explore));
    struct Near {
      double left;
      std::vector<Squeezer::Pose> poses;
    };
    std::vector<Near> pool;
    while (work() < explore_limit && !stale()) {
      const uint32_t last = static_cast<uint32_t>(q.on.size() - 1);
      if (q.on[last].empty()) break;  // the cuts below remove the sheet
      if (pool.empty()) {
        const i64 length = q.used(last);
        const i64 target = length - std::max(length * PNC_TUNE(EXPLORE_STEP) / 10000, CUT_LEAST);
        if (target <= edge_) break;
        if (split_bits & 4) q.shift(q.between(0, length), length - target);
        else if (split_bits & 2) q.shift(length / 2, length - target);
        if (!q.cut(target)) break;
      }
      const bool ok = q.separate(explore_limit, !pool.empty()) && q.rebuild();
#ifdef PNC_PROFILE
      if (PNC_TUNE(TRACE)) {
        std::fprintf(stderr, "  explore end %lld %s left %.0f pool %zu work %llu\n", static_cast<long long>(q.end.back()),
                     ok ? "ok" : "no", q.left, pool.size(), static_cast<unsigned long long>(work()));
      }
#endif
      if (ok) {
        held = q.poses();
        held_end = q.end;
        const i64 now = q.used(static_cast<uint32_t>(q.on.size() - 1));
        if (q.on.size() < best_sheets || (q.on.size() == best_sheets && now < best_length)) {
          best_sheets = q.on.size();
          best_length = now;
          accepted = std::move(q.built);
          improved = true;
        last_gain = work();
          best_poses = held;
          best_end = held_end;
        }
        pool.clear();
        continue;
      }
      if (work() >= explore_limit) break;
      Near near{q.left, q.poses()};
      const auto at = std::upper_bound(pool.begin(), pool.end(), near.left,
                                       [](double v, const Near& n) { return v < n.left; });
      pool.insert(at, std::move(near));
      if (pool.size() > EXPLORE_POOL) pool.pop_back();
      const double u = static_cast<double>(q.next() >> 11) * (1.0 / 9007199254740992.0);
      const size_t pick = std::min(pool.size() - 1, static_cast<size_t>(u * u * static_cast<double>(pool.size())));
      q.restore(pool[pick].poses);
      if (!(PNC_TRADE && q.trade())) q.swap_large();
    }
    q.end = held_end = best_end;
    q.restore(best_poses);
    held = best_poses;
  };
  if (PNC_TUNE(DIVIDE) > 0 && q.on.size() > 1 && squeeze_mode_ != 2) {
    const uint64_t start = work();
    const uint64_t limit = start + (work_limit - start) / 100 * static_cast<uint64_t>(PNC_TUNE(DIVIDE));
    const uint64_t each = (limit - start) / DIVIDE_SHARE;
    [[maybe_unused]] int tried = 0, made = 0;
    [[maybe_unused]] auto last_area = [&]() {
      double sum = 0;
      for (uint32_t i : q.on.back()) sum += shapes_[q.items[i].part].area;
      return sum;
    };
    PNC_ONLY(const double area_before = last_area());
    q.locked = true;
    while (work() < limit && q.on.size() > 1) {
      const uint32_t last = static_cast<uint32_t>(q.on.size() - 1);
      if (q.on[last].empty()) break;  // the cuts below remove the sheet
      q.end[last] = q.used(last);     // the last sheet may not grow
      ++tried;
      const bool ok = q.division_move() && q.separate(std::min(limit, work() + each)) && q.rebuild();
      if (ok) {
        held = q.poses();
        held_end = q.end;
        best_sheets = q.on.size();
        best_length = q.on[last].empty() ? 0 : q.used(last);
        accepted = std::move(q.built);
        improved = true;
        last_gain = work();
        best_poses = held;
        best_end = held_end;
        ++made;
      } else {
        q.end = held_end;
        q.restore(held);
      }
    }
    q.locked = false;
    PNC_ONLY(std::fprintf(stderr, "  divide: tries %d made %d, last sheet %zu parts, area %.0f -> %.0f mm2, end %lld, work %llu\n",
                          tried, made, q.on.back().size(), area_before, last_area(),
                          static_cast<long long>(q.used(static_cast<uint32_t>(q.on.size() - 1))),
                          static_cast<unsigned long long>(work() - start)));
  }
  if (PNC_TUNE_AS(EXPLORE, config_.explore) > 0 && !PNC_TUNE_AS(EXPLORE_LATE, config_.explore_late) && !config_.extra &&
      squeeze_mode_ != 2) {
    explore();
  }
  const uint64_t own_work = work_limit - work();
  // SearchConfig::compress: the work kept back for the compression that follows the search (the extra phase's, with
  // extra). squeeze_mode_ (stagnate with compress): a start keeps none back (1); the compression alone has it all (2).
  uint64_t reserve = PNC_TUNE_AS(COMPRESS, config_.compress) > 0 && !config_.extra && squeeze_mode_ != 1 ? own_work / 100 * static_cast<uint64_t>(PNC_TUNE_AS(COMPRESS, config_.compress)) : 0;
  if (squeeze_mode_ == 2) reserve = own_work;
  work_limit -= reserve;
  [[maybe_unused]] auto compress = [&]() {
    const uint64_t start = work(), limit = work_limit + reserve;
    [[maybe_unused]] int made = 0, tried = 0;
    [[maybe_unused]] const i64 length_before = best_length;
    while (work() < limit && q.on.size() == best_sheets) {
      const uint32_t last = static_cast<uint32_t>(q.on.size() - 1);
      q.end = best_end;
      q.restore(best_poses);
      if (q.on[last].empty()) break;
      const i64 length = q.used(last);
      const double ratio = static_cast<double>(work() - start) / static_cast<double>(limit - start);
      const i64 from = PNC_TUNE(COMPRESS_FROM), to = PNC_TUNE(COMPRESS_TO);
      const i64 step = from + static_cast<i64>(ratio * static_cast<double>(to - from));
      const i64 delta = std::max(length * step / 1000000, COMPRESS_LEAST);
      const i64 target = length - delta;
      if (target <= edge_) break;
      if (PNC_TUNE(COMPRESS_SPLIT)) q.shift(q.between(0, length), delta);
      ++tried;
      const bool ok = q.cut(target) && q.separate(limit) && q.rebuild();
#ifdef PNC_PROFILE
      if (PNC_TUNE(TRACE)) {
        std::fprintf(stderr, "  compress %lld -> %lld (%lld ppm) %s left %.0f work %llu\n", static_cast<long long>(length),
                     static_cast<long long>(target), static_cast<long long>(step), ok ? "ok" : "no", q.left,
                     static_cast<unsigned long long>(work()));
      }
#endif
      if (!ok) continue;
      const i64 now = q.used(static_cast<uint32_t>(q.on.size() - 1));
      if (q.on.size() < best_sheets || (q.on.size() == best_sheets && now < best_length)) {
        best_sheets = q.on.size();
        best_length = now;
        accepted = std::move(q.built);
        improved = true;
        last_gain = work();
        best_poses = q.poses();
        best_end = q.end;
        ++made;
      }
    }
    PNC_ONLY(std::fprintf(stderr, "  compress: tries %d made %d, end %lld -> %lld, work %llu\n", tried, made,
                          static_cast<long long>(length_before), static_cast<long long>(best_length),
                          static_cast<unsigned long long>(work() - start)));
  };
  bool second = false;
  uint64_t second_from = 0;
  // SearchConfig::fine / PNC_FINE_MAIN: from here on a pair is measured on the finest outlines' no-fit polygon, taken as it is
  // first asked for, until those have cost `budget` more counted units.
  auto fine_pairs = [&](uint64_t budget) {
    if (fine_shapes_.empty() || shapes_.size() > config_.sq_types) return;
    const size_t keys = shapes_.size() * 4;
    if (!q.fine_on) q.fine_pair.assign(keys * keys, 0);
    q.fine_limit = fine_cache_.work() + budget;
    q.fine_on = true;
    // The pairs in contact in the best layout first: boxes within the spacing and both outline errors.
    for (const auto& list : q.on) {
      for (size_t a = 0; a < list.size(); ++a) {
        for (size_t b = 0; b < list.size(); ++b) {
          if (a == b) continue;
          const auto &ia = q.items[list[a]], &ib = q.items[list[b]];
          const i64 reach = spacing_ + 2 * (shapes_[ia.part].turns[0].outline_error + shapes_[ib.part].turns[0].outline_error);
          const Box& ba = q.box[list[a]];
          const Box grown{ba.x0 - reach, ba.y0 - reach, ba.x1 + reach, ba.y1 + reach};
          if (!overlaps(grown, q.box[list[b]])) continue;
          const size_t fixed = static_cast<size_t>(ia.part) * 4 + static_cast<size_t>(ia.ri);
          const size_t moving = static_cast<size_t>(ib.part) * 4 + static_cast<size_t>(ib.ri);
          NfpCache& cache = q.cache_for(fixed, moving);
          if (&cache == &fine_cache_) {
            const PlacedNfp& ref = fine_cache_.pair_of(fixed, moving);
            if (ref.base) fine_cache_.tested(ref);
          }
        }
      }
    }
  };
  if (PNC_FINE_MAIN) fine_pairs(own_work / 100 * PNC_FINE_MAIN);
again:
  for (i64 share = second ? PNC_TUNE(KICK_CUT) : PNC_TUNE(CUT_START); work() < work_limit && !stale();) {
    // explore_late 2: only where the squeeze would give up, so the tries before it are the base search's own.
    if (PNC_TUNE_AS(EXPLORE, config_.explore) > 0 && !explored && (!config_.extra || second) && (!PNC_FLOOR || work() >= floor_end || gave_up) && failed >= (PNC_EXPLORE_AFTER ? PNC_EXPLORE_AFTER : PNC_TUNE_AS(EXPLORE_LATE, config_.explore_late) == 2 ? PNC_TUNE(LAST_TRIES) : 1) &&
        q.on.size() == best_sheets) {
      q.end = held_end = best_end;
      q.restore(best_poses);
      held = best_poses;
      explore();
      failed = 0;
      share = PNC_TUNE(KICK_CUT);
      continue;
    }
    if (failed >= PNC_TUNE(LAST_TRIES)) {
      gave_up = true;
      if (config_.extra && !second) break;  // the base search ends here
      // No giving up (a work scale over 1, persist or extra): back to the best layout, and on with other samples and
      // kicks; with persist the exploration runs again from there. Without any of them the squeeze ends here.
      // A squeeze that has gained nothing by the time the base search would give up ends there, as the base
      // search does: the layout is taken to be at its best (parts in holes, a first layout already tight).
      if (!(config_.work_scale > 1 || config_.persist || config_.extra)) break;
      if (config_.persist && !improved) break;
      if (PNC_RESTART) break;  // the next path takes the work that is left
      if (config_.persist || config_.extra) explored = false;
      if (q.on.size() != best_sheets) break;
      q.end = held_end = best_end;
      q.restore(best_poses);
      held = best_poses;
      failed = 1;
      share = PNC_TUNE(CUT_START) / 4;
    }
    const uint32_t last = static_cast<uint32_t>(q.on.size() - 1);
    if (q.on[last].empty()) {
      // Every part of the last sheet found room on the others: one sheet fewer.
      if (last == 0) break;
      q.on.pop_back();
      q.format.pop_back();
      q.end.pop_back();
      held_end = q.end;
      held = q.poses();
      share = CUT_START;
      continue;
    }
    const i64 length = q.used(last);
    // A kick, every KICK_EVERY failed tries at the smallest cut: the last sheet gets KICK_GROW per mille more
    // length and KICK_SWAPS pairs change places; when that comes apart, the tries go on from there.
    const bool kick = failed > 0 && failed % PNC_TUNE(KICK_EVERY) == 0;
    i64 target = length - std::max(length * share / 1000, CUT_LEAST);
    if (kick) {
      target = std::min(length + length * PNC_TUNE(KICK_GROW) / 1000, length_[q.format[last]] - edge_ - CANDIDATE_MARGIN);
      for (int k = 0; k < PNC_TUNE(KICK_SWAPS); ++k) q.swap_two();
    } else if (failed > 0 && PNC_TUNE(SWAPS)) {
      if (!(PNC_TRADE && q.trade())) q.swap_two();
    }
    bool ok = false;
    ++tries;
    const bool send = !kick && PNC_TUNE(SEND_EVERY) > 0 && q.on.size() > 1 && tries % PNC_TUNE(SEND_EVERY) == 0;
    [[maybe_unused]] const char* why = "cut";
    if (!kick && (split_bits & 1) && (!(split_bits & 16) || after_fail) && share <= PNC_TUNE(SPLIT_SHARE) && target > edge_) q.shift(q.between(0, length), length - target);
    if (target > edge_ && q.cut(target, send)) {
      if (PNC_TUNE(CUT_STRIKES) != STRIKES) q.strike_limit = !kick && share > config_.cut_end ? PNC_TUNE(CUT_STRIKES) : 0;
      const bool apart = q.separate(work_limit);
      q.strike_limit = 0;
      ok = apart && q.rebuild();
      why = ok ? "ok" : apart ? "exact test" : work() >= work_limit ? "work" : "overlap left";
      if (!ok && !kick && PNC_TUNE(POOL_TRIES) > 0 && share <= PNC_TUNE(POOL_SHARE)) {
        // From the layouts of least overlap of the tries so far at this length: the best one first, then the
        // others in turn, each with two parts swapped.
        struct Near {
          double left;
          std::vector<Squeezer::Pose> poses;
        };
        std::vector<Near> pool;
        auto keep = [&]() {
          pool.push_back(Near{q.left, q.poses()});
          std::stable_sort(pool.begin(), pool.end(), [](const Near& a, const Near& b) { return a.left < b.left; });
          if (pool.size() > static_cast<size_t>(POOL_SIZE)) pool.pop_back();
        };
        keep();
        for (int t = 0; t < PNC_TUNE(POOL_TRIES) && !ok && work() < work_limit; ++t) {
          q.restore(pool[static_cast<size_t>(t) % pool.size()].poses);
          q.swap_two();
          ok = q.separate(work_limit, true) && q.rebuild();
          if (!ok) keep();
        }
      }
    }
#ifdef PNC_PROFILE
    if (PNC_TUNE(TRACE)) {
      std::fprintf(stderr, "  %s %lld -> %lld (%lld) %s [%s, left %.0f, hits %zu, rounds %llu] work %llu\n", kick ? "kick" : "cut",
                   static_cast<long long>(length), static_cast<long long>(target), static_cast<long long>(share),
                   ok ? "ok" : "no", why, q.left, q.hits.size(), static_cast<unsigned long long>(q.n_rounds),
                   static_cast<unsigned long long>(work()));
    }
#endif
    after_fail = !ok;
    if (ok) {
      held = q.poses();
      held_end = q.end;
      const i64 now = q.used(static_cast<uint32_t>(q.on.size() - 1));
      if (q.on.size() < best_sheets || (q.on.size() == best_sheets && now < best_length)) {
        best_sheets = q.on.size();
        best_length = now;
        accepted = std::move(q.built);
        improved = true;
        last_gain = work();
        best_poses = held;
        best_end = held_end;
      }
      if (kick) {
        ++failed;  // the count goes on: a kick is not progress
        share = PNC_TUNE(KICK_CUT);
      } else {
        failed = 0;
      }
    } else {
      q.end = held_end;
      q.restore(held);
      if (share == config_.cut_end || kick) ++failed;
      share = std::max(share / 2, config_.cut_end);
    }
  }
  if (config_.extra && !second && improved && !cache_.spent() && q.on.size() == best_sheets) {
    second = true;
    second_from = work();
    work_limit = second_from + own_work / 100 * config_.extra;
    reserve = PNC_TUNE_AS(COMPRESS, config_.compress) > 0 ? own_work / 100 * config_.extra / 100 * static_cast<uint64_t>(PNC_TUNE_AS(COMPRESS, config_.compress)) : 0;
    work_limit -= reserve;
    if (config_.fine) fine_pairs(own_work / 100 * config_.extra / 100 * config_.fine);
    cache_.allow_builds(config_.nfp_builds() / 100 * config_.extra);
    q.end = held_end = best_end;
    q.restore(best_poses);
    held = best_poses;
    failed = 1;
    explored = false;
    gave_up = true;
    goto again;
  }
  if (reserve > 0 && (improved || squeeze_mode_ == 2) && (second || !config_.extra) && !stale()) compress();
  if (second) {
    extra_ += work() - second_from;  // not counted against the calculation's limit
    cache_.allow_builds(0);
  }
#ifdef PNC_PROFILE
  {
    i64 worst = 0, sum = 0;
    for (const auto& item : q.items) {
      worst = std::max(worst, shapes_[item.part].turns[0].outline_error);
      sum += shapes_[item.part].turns[0].outline_error;
    }
    std::fprintf(stderr, "  outline error: worst %lld mean %lld um\n", (long long)worst, (long long)(sum / (i64)q.items.size()));
  }
  std::fprintf(stderr, "  poles: rounds on poles %llu pole depths %llu\n", (unsigned long long)q.n_coarse, (unsigned long long)q.n_pole);
  std::fprintf(stderr, "  squeeze: items %zu rounds %llu moves %llu moved %llu energy %llu depth %llu dist %llu edges/dist %llu\n",
               q.items.size(), (unsigned long long)q.n_rounds, (unsigned long long)q.n_moves, (unsigned long long)q.n_moved,
               (unsigned long long)q.n_energy, (unsigned long long)q.n_depth, (unsigned long long)q.n_dist,
               (unsigned long long)(q.n_dist ? q.n_edges / q.n_dist : 0));
#endif
  if (!improved) return packed_earlier;
  plan.sheets.resize(q.first);
  for (Filled& sheet : accepted) {
    if (!sheet.placed.empty()) plan.sheets.push_back(std::move(sheet));
  }
  return true;
}

// The parts of `sheet` slide left, then down, as far as the exact test accepts: from the leftmost part on, each
// tested against every other part where it stands now, so the sheet is a legal layout after every move. A step
// that is refused is halved; one that is accepted is taken again (a part may pass another: the position counts,
// not the way there). A part in another part's hole is left where it is. Up to COMPACT_PASSES passes, while a part moved and the work lasts. True when a part moved.
bool Engine::compact(Filled& sheet, uint64_t work_limit) {
  const size_t f = sheet.format;
  const size_t n = sheet.placed.size();
  if (n == 0 || n > SQUEEZE_MAX_ITEMS) return false;
  Grid grid(length_[f], width_[f], cell_size(f));
  for (size_t i = 0; i < n; ++i) grid.add(static_cast<uint32_t>(i), sheet.placed[i].bounds);
  std::vector<uint32_t> order(n);
  for (uint32_t i = 0; i < n; ++i) order[i] = i;
  const i64 far = std::numeric_limits<i64>::max() / 4;
  bool any = false;
  probe_ = false;
  for (int pass = 0; pass < PNC_TUNE(COMPACT_PASSES); ++pass) {
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
      const Placed &pa = sheet.placed[a], &pb = sheet.placed[b];
      if (pa.x != pb.x) return pa.x < pb.x;
      if (pa.y != pb.y) return pa.y < pb.y;
      return a < b;
    });
    bool moved = false;
    for (uint32_t i : order) {
      if (work() >= work_limit) return any;
      Placed& p = sheet.placed[i];
      const Turn& turn = *p.turn;
      // A part that lies in another part's hole stays there: a slide could take it out of the hole, and the
      // room in holes is what the fill gave it.
      bool in_hole = false;
      for (size_t j = 0; j < n && !in_hole; ++j) {
        if (j == i) continue;
        const Placed& host = sheet.placed[j];
        for (const Hole& hole : host.turn->holes) {
          if (p.bounds.x0 >= hole.bounds.x0 + host.x && p.bounds.y0 >= hole.bounds.y0 + host.y &&
              p.bounds.x1 <= hole.bounds.x1 + host.x && p.bounds.y1 <= hole.bounds.y1 + host.y) {
            in_hole = true;
            break;
          }
        }
      }
      if (in_hole) continue;
      const size_t key = static_cast<size_t>(p.part) * 4 + static_cast<size_t>(p.ri);
      const Box kept = p.bounds;
      p.bounds = Box{far, far, -far, -far};  // no box overlaps it: the part is not tested against itself
      Placed spot{};
      auto free = [&](i64 x, i64 y) {
        uint32_t hint = UINT32_MAX;
        return free_at(sheet.placed, grid, f, key, turn, x, y, spot, hint);
      };
      i64 x = p.x, y = p.y;
      for (int axis = 0; axis < 2; ++axis) {
        for (i64 step = std::max(turn.w, turn.h); step >= COMPACT_END && work() < work_limit;) {
          const i64 nx = axis == 0 ? x - step : x, ny = axis == 0 ? y : y - step;
          if (free(nx, ny)) x = nx, y = ny;
          else step /= 2;
        }
      }
      if ((x != p.x || y != p.y) && free(x, y)) {
        spot.part = p.part;
        spot.rotation = p.rotation;
        spot.ri = p.ri;
        spot.turn = p.turn;
        p = std::move(spot);
        for (i64 j = grid.cy(p.bounds.y0); j <= grid.cy(p.bounds.y1); ++j) {
          for (i64 c = grid.cx(p.bounds.x0); c <= grid.cx(p.bounds.x1); ++c) {
            auto& cell = grid.cells[static_cast<size_t>(j * grid.nx + c)];
            if (std::find(cell.begin(), cell.end(), i) == cell.end()) cell.push_back(i);
          }
        }
        moved = any = true;
      } else {
        p.bounds = kept;
      }
    }
    if (!moved) break;
  }
  return any;
}

#if PNC_DIAG_SEP
#include "diag_sep.inc"
#endif

}  // namespace pnc
