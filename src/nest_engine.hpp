// nest_engine.hpp: the engine of one calculation. Its methods are defined by
// responsibility:
//   shape.cpp        the parts as turns, holes and outlines (construction)
//   collide.cpp      the collision test of a candidate (the grid, quick verdicts, hole and exact tests)
//   fill.cpp         the candidates and the fill of one sheet
//   beam.cpp         the beam fill of the search (1.9.0)
//   squeeze.cpp      the squeeze of the search (1.9.0)
//   pack.cpp         the fill memo, the sheets of a strategy, the three strategies, the search's shares and compute()
//   result_json.cpp  the result JSON
// The no-fit polygons are nfp.hpp's cache; the geometry is geometry.hpp's.
//
// All geometry is in integers at 1 µm. Each part's envelope is inflated by half the spacing with round joins
// (fixed arc tolerance), and two placed parts collide when the intersection of their inflated envelopes is not
// empty. The edge distance holds to the sheet: the envelope's bounding box lies more than edge_mm inside every
// edge (touching collides). Candidates sit 2 µm beyond the spacing (and the edge distance), so a part never
// merely touches what it is placed against. A part takes only the rotations of the rotation step (90: 0, 90, 180
// and 270°; 180: 0 and 180°; 0: none), and the free strip on the last sheet is a remnant from remnant_min_mm.
//
// Part in part: a placed part's solid is its inflated envelope minus its holes, each shrunk by half the
// spacing. A candidate whose inflated envelope lies inside one shrunk hole does not collide with that part, so the
// spacing holds to the hole's edge as it does between parts. A placed part's holes add candidates inside them, and
// the position that centres a part's bounding box on the hole's.
//
// True shape (1.5.0): each sheet is filled with the bounding-box candidates of 1.4.0 and twice with
// true-shape candidates as well (no-fit polygon vertices and crossings, inner-fit positions in holes, holes first),
// at the bottom-left spot over the turns and (1.5.1) at the turn that leaves the shortest used length; per format
// the fill that places more large parts (a larger sum of area^1.5), or as much and ends further left, is that
// format's sheet, and the formats are compared by utilisation as before. Per pair of (part, turn) a
// no-fit polygon is built once from the outlines simplified with a known error, as three polygons: one that
// proposes candidates, a core that lies inside the exact collision region and an outer one that contains it. A
// candidate strictly inside the core collides and one outside the outer does not; only the band between them takes
// the exact test, so every answer is the exact one. Rectangles without holes take only the first fill and give the
// bytes of 1.4.0.
//
// Search (1.9.0): after the plain fills a counted amount of work (work()) goes to a beam fill per sheet (beam.cpp)
// and a squeeze step that moves placed parts (squeeze.cpp); a plan replaces the plain one only when it is better
// (better()), and every placement of it was accepted by free_at.
//
// Odd-angle normalisation (1.6.0, normalise.hpp): under the 90 setting a part type drawn at an angle is first turned
// to its minimum-area bounding rectangle (packed as an outline that holds the exact turn); its placements report
// the quarter turn plus that angle, and the exact part's bounding-box minimum.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "engine.hpp"
#include "geometry.hpp"
#include "nest_types.hpp"
#include "nfp.hpp"
#include "normalise.hpp"
#include "raster.hpp"

namespace pnc {

// A uniform grid over the placed parts' inflated bounding boxes: a query visits only the parts whose box shares a
// cell with the candidate's, instead of every part on the sheet. It changes which parts are looked at, never the
// answer: a part whose box does not overlap cannot collide.
struct Grid {
  i64 cell = 1;
  i64 nx = 1, ny = 1;
  std::vector<std::vector<uint32_t>> cells;
  std::vector<uint32_t> seen;  // per placed part: the query that last visited it
  uint32_t query = 0;

  Grid(i64 length, i64 width, i64 cell_size) : cell(std::max<i64>(cell_size, 1)) {
    nx = std::max<i64>(1, (length + cell - 1) / cell + 1);
    ny = std::max<i64>(1, (width + cell - 1) / cell + 1);
    cells.resize(static_cast<size_t>(nx * ny));
  }
  i64 cx(i64 x) const { return std::clamp<i64>(x / cell, 0, nx - 1); }
  i64 cy(i64 y) const { return std::clamp<i64>(y / cell, 0, ny - 1); }
  void add(uint32_t index, const Box& b) {
    seen.push_back(0);
    for (i64 j = cy(b.y0); j <= cy(b.y1); ++j) {
      for (i64 i = cx(b.x0); i <= cx(b.x1); ++i) cells[static_cast<size_t>(j * nx + i)].push_back(index);
    }
  }
};

// The fill's state per (part, turn) key on one sheet. The sheet only fills up, so a candidate refused once always
// will be: shared candidates refused are remembered in `refused`, and `prefix` counts the leading candidates in
// sorted order that are all refused, so a scan starts after them (a candidate inserted inside that run shortens it
// to the insertion point). The true-shape candidates (`own`) keep their refusal in their entry, with the same run.
struct KeyState {
  std::unordered_set<Point, PointHash> refused;
  size_t prefix = 0;
  std::vector<Candidate> own;  // sorted
  size_t own_prefix = 0;
  size_t own_seen = 0;               // placed parts that have added their candidates to `own`
  std::vector<Candidate> in_holes;   // candidates inside holes of placed parts, sorted
  size_t holes_seen = 0;             // holed parts (SheetState::holed) that have added theirs
  uint32_t hint = UINT32_MAX;        // the placed part that refused this key last
  bool nowhere = false;              // no position on the sheet can hold the key (Engine::feasible_map)
};


// One sheet being filled.
struct SheetState {
  SheetState(size_t format, size_t keys, i64 length, i64 width, i64 cell)
      : candidates{}, keys(keys), grid(length, width, cell) {
    filled.format = format;
  }
  std::vector<Point> candidates;  // the shared (bounding-box) candidates, sorted
  std::vector<KeyState> keys;
  std::vector<size_t> holed;  // placed parts with holes
  Grid grid;
  Filled filled;
  i64 used_end = 0;  // the far right end of the parts placed so far
  // The cells blocked by the first `raster_seen` placed parts (Engine::feasible_map), made on first use.
  SheetRaster raster;
  size_t raster_seen = 0;
};

// A part's best spot so far in one fill.
struct Choice {
  bool found = false;
  Point at{0, 0};
  int ri = 0;
  Placed spot{};
};

class Engine {
 public:
  // `input` is what is packed; `drawn`, when given, is the same input before normalisation (normalise.hpp), whose
  // areas the parts keep, and `turns` the normalisation of each part.
  explicit Engine(const Input& input, const Input* drawn = nullptr, std::vector<normalise::Turn> turns = {});

  // One strategy's result JSON; `used_out`, when given, counts the sheets per format. `plain` is the
  // strategy's plain fill (1.8.0's result with the turn order of 1.9.0); `improve` then spends the search's work up
  // to `work_limit` on it and keeps a better plan.
  void plain(Strategy strategy);
  void improve(Strategy strategy, uint64_t work_limit);
  std::string json(Strategy strategy, size_t* used_out = nullptr) const;
  uint64_t work_now() const { return work(); }
  bool searches() const { return search_; }
  bool same_order(Strategy a, Strategy b) const { return instances_[a] == instances_[b]; }
  void share(Strategy from, Strategy to) { plans_[to] = plans_[from]; }
  // The preset's work limit (nest_types.hpp SearchConfig).
  uint64_t preset_work_limit() const { return config_.work_limit(); }
  // PNC_DIAG_START (diagnosis, diag_start.inc): a given layout as the strategy's plan.
  bool start_from(Strategy strategy, const double* poses, int64_t n);

 private:
  // shape.cpp
  Shape make_shape(const Part& part, const Part& drawn) const;
  void add_holes(Shape& shape, const Part& part, const Part& drawn, const std::vector<Point>& sizes) const;
  void mark_repeats(Shape& shape) const;
  void add_solid_inside(Shape& shape) const;
  bool could_fit(int part, size_t f) const;

  // collide.cpp
  enum Verdict { CLEAR, COLLIDES, DEFER, EXACT };
  i64 cell_size(size_t f) const;
  Verdict quick_test(const Turn& turn, size_t key, i64 x, i64 y, const Box& b, const Placed& other);
  bool free_at(const std::vector<Placed>& placed, Grid& grid, size_t f, size_t key, const Turn& turn, i64 x, i64 y,
               Placed& spot, uint32_t& hint);
  // The work counted so far (SearchConfig::work_limit): the engine's own count plus the no-fit sums' edge pairs.
  uint64_t work() const { return work_ + cache_.work() + fine_cache_.work() - extra_; }
  uint64_t extra_ = 0;  // SearchConfig::extra: work of a squeeze's extra phase, kept out of the count

  // fill.cpp
  bool feasible_map(SheetState& sheet, int part, int ri, std::vector<CellRun>& map);
  void own_candidates(const SheetState& sheet, size_t from, size_t key, const Turn& turn,
                      const std::vector<CellRun>* map, std::vector<Point>& fresh);
  void first_in_holes(SheetState& sheet, int part, Choice& best);
  void scan_turn(SheetState& sheet, int part, int ri, Mode mode, const std::array<i64, 3>* score_best, Choice& best);
  Filled fill(size_t f, const std::vector<int>& remaining, Mode mode);
  void place(SheetState& sheet, int part, int ri, const Point& at, Placed&& spot, size_t slot);
  void free_spots(SheetState& sheet, int part, int ri, std::vector<Point>& out);

  // pack.cpp
  struct Run {
    int part;
    size_t start, count;
  };
  struct Memo {
    std::vector<Run> runs;  // count: the instances placed
    std::vector<char> ran_out;
    // Per run: its length when the fill was made, the most instances any state of the fill held (a plain fill:
    // the instances placed) and whether the fill looked at a free spot for it at all.
    std::vector<size_t> total, peak;
    std::vector<char> touched;
    uint64_t budget = 0;  // of a beam fill: its share of the work
    std::vector<std::pair<size_t, size_t>> at;  // per taken slot: its run and its offset in the run
    Filled filled;
  };
  static constexpr size_t MEMO_PER_FORMAT = 16;
  bool runs_of(const std::vector<int>& remaining, std::vector<Run>& runs) const;
  Filled remembered_fill(size_t f, const std::vector<int>& remaining, Mode mode);
  double sheet_area(size_t f) const { return in_.formats[f].length_mm * in_.formats[f].width_mm; }
  double utilisation(const Filled& filled) const { return filled.area / sheet_area(filled.format); }
  // The part area per cost of one sheet: the sheet's area plus its handling cost. With a cost of 0 the same double
  // as utilisation() (x + 0.0 is x), so the default gives the bytes of a pure material choice.
  double per_cost(const Filled& filled) const { return filled.area / (sheet_area(filled.format) + sheet_cost_); }
  void pack(std::vector<int> remaining, const std::vector<size_t>& allowed, std::vector<i64>* stock_left,
            size_t max_sheets, std::vector<Filled>& sheets, std::vector<int>& rest);
  void instances(Strategy strategy, std::vector<int>& fits, std::vector<int>& oversized) const;
  void pack_stock(const std::vector<int>& remaining, std::vector<Filled>& sheets, std::vector<int>& rest);
  // A strategy's sheets and the instances left over.
  struct Plan {
    std::vector<Filled> sheets;
    std::vector<int> rest;
  };
  void plan(Strategy strategy, const std::vector<int>& remaining, Plan& out);
  bool better(const Plan& a, const Plan& b) const;
  // The part's turn in place `oi` of the order its turns are tried in: the shape's own (nest_types.hpp), or the
  // drawing's while the search packs once more in that order.
  int turn_at(int part, int oi) const { return drawn_order_ ? oi : shapes_[part].order[oi]; }
  // PNC_CONSTRUCT: a turn the current further first layout leaves out (pack.cpp construct_variant), per key.
  bool barred(int part, int ri) const { return !barred_.empty() && barred_[static_cast<size_t>(part) * 4 + static_cast<size_t>(ri)]; }
  bool construct_variant(int variant);
  std::vector<char> barred_;
  i64 used_end(const Filled& sheet) const;

  // beam.cpp
  void make_profiles();
  Filled beam_fill(size_t f, const std::vector<int>& remaining, const std::vector<Run>& runs);

  // squeeze.cpp
  friend struct Squeezer;
  bool squeeze(Plan& plan, bool last_sheet_only, uint64_t work_limit);
  bool load_sheets(Strategy strategy, Plan& plan, uint64_t work_limit, bool gate = true);  // SearchConfig::load (squeeze.cpp)
  bool load_one(Filled& sheet, std::vector<int>& pool, uint64_t work_limit);
  bool loaded_ = false;
  bool one_sheet_job(Strategy strategy) const;  // PNC_LOAD_AREA (pack.cpp)  // loaded_: the full sheets of the plan were loaded again
  bool squeeze_path(Plan& plan, bool last_sheet_only, uint64_t work_limit);
  uint64_t path_ = 0;  // PNC_PATHS: the path the squeeze is on
  uint64_t stale_work_ = 0;  // SearchConfig::stagnate: the work without a gain that ends a start (0: none)
  int squeeze_mode_ = 0;      // stagnate with compress (SearchConfig): 1 a start without its own compression, 2 the compression alone
  // PNC_POLES (experiment flag): per (part, turn) key the part's poles, and the part types that have theirs.
  struct Pole {
    double x, y, r;
  };
  std::vector<std::vector<Pole>> poles_;
  std::vector<char> poles_made_;
  int order_ = 0;  // SearchConfig::starts: the instances' order of a further first layout (pack.cpp), 0 the default
  bool compact(Filled& sheet, uint64_t work_limit);

  // result_json.cpp
  bool kg(double area_mm2, double& out) const;
  std::string result(Strategy strategy, const std::vector<Filled>& filled, const std::vector<int>& not_fitted) const;

  const Input& in_;
  const Input& drawn_;
  std::vector<normalise::Turn> turns_;  // per part, or empty: none turned
  const SearchConfig config_;  // of the input's preset and seed (nest_types.hpp)
  i64 spacing_ = 0, edge_ = 0, remnant_min_ = 0;
  double sheet_cost_ = 0;  // the handling cost of a sheet in mm² of material (Input::sheet_cost_m2)
  std::array<bool, 4> allowed_{};
  std::vector<i64> length_, width_;
  std::vector<Shape> shapes_;
  size_t nfp_vertices_ = NFP_MAX_VERTICES, nfp_pieces_ = NFP_MAX_PIECES;  // the outlines' bounds (shape.cpp)
  bool alone_ = false;  // squeeze: an earlier sheet is being squeezed alone
  bool plain_phase_ = true;  // PLAIN_LIMIT bounds the plain fills only: false once the search starts
  bool boxed_ = false;  // past PLAIN_LIMIT: a part is tested as its box (legal, looser) and no map is made
  uint64_t plain_weight_ = PLAIN_MANY;  // tenths: what a unit of plain-fill work counts against PLAIN_LIMIT
  bool nfp_ = false;         // some part is not its own bounding box
  bool shape_mode_ = false;  // the true-shape fill runs too
  size_t keys_ = 0;          // (part, turn) keys: part * 4 + turn
  // SearchConfig::fine: the shapes once more with the finest outlines, and their no-fit polygons, for the pairs the
  // squeeze's extra phase asks about (squeeze.cpp); empty when the outlines are already the finest or it is 0.
  std::vector<Shape> fine_shapes_;
  // make_shape's outlines and their convex pieces (as indices), kept while the shapes are made.
  mutable std::vector<std::pair<Path64, std::vector<std::vector<size_t>>>> pieces_memo_;
  NfpCache fine_cache_;
  NfpCache cache_;           // the no-fit polygons and inner-fit candidates, made on first use
  // The raster of the "fits nowhere" test (raster.hpp): cell side and origin, and per (part, turn) key its
  // pattern and the boxes of its shrunk holes (2 µm larger).
  i64 raster_cell_ = RASTER_CELL, raster_origin_ = 0;
  std::vector<std::vector<CellRun>> patterns_;
  std::vector<std::vector<Box>> hole_boxes_;
  std::vector<std::vector<Memo>> memo_;  // per format and mode: the fills to reuse (pack.cpp)
  // The search (1.9.0).
  bool search_ = false;        // the input asks for it and some part is not a rectangle
  uint64_t work_ = 0;          // see work()
  bool probe_ = false;         // free_at: the caller wants the verdict only, not the placed envelope
  bool drawn_order_ = false;   // see turn_at
  Mode beam_ = BOX;            // BEAM or BEAM_ORDERED while pack() also tries the beam fill, else BOX
  uint64_t beam_budget_ = 0;   // the work one beam fill may spend
  uint64_t beam_stop_ = 0;     // no beam fill starts past this work
  std::vector<size_t> beam_peak_;   // of the last beam fill, per run: see Memo
  std::vector<char> beam_touched_;
  i64 sky_band_ = SKY_BAND;
  std::vector<std::vector<i64>> profiles_;  // per (part, turn) key: the right end of its envelope per skyline row
  std::array<Plan, 3> plans_;
  std::array<uint64_t, 3> plain_work_{};
  std::array<std::vector<int>, 3> oversized_, instances_;
  // Scratch space reused by every call (one thread).
  std::vector<Point> scratch_crossings_, scratch_fresh_, scratch_inside_;
  std::vector<Candidate> scratch_merged_;
  std::vector<i64> scratch_xs_, scratch_ys_;
  std::vector<uint32_t> scratch_exact_, scratch_deferred_;
  std::vector<CellRun> scratch_runs_, scratch_map_;
  RasterScratch scratch_raster_;  // of inside_cells (raster.hpp)
};

}  // namespace pnc
