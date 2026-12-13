// nest_types.hpp: the engine's constants, bounds and data types (boxes, turns, shapes, placed parts, fills).
// Internal to the engine (src/*.cpp), not part of the C interface.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include "clipper2/clipper.h"

namespace pnc {

using Clipper2Lib::Path64;
using Clipper2Lib::Paths64;
using Clipper2Lib::Point64;
using i64 = int64_t;
using i128 = __int128;

constexpr double UNITS_PER_MM = 1000.0;  // 1 µm
constexpr i64 CANDIDATE_MARGIN = 2;      // 0.002 mm
constexpr double ARC_TOLERANCE = 2.0;    // µm: a round join's chords lie at most this far inside the arc
// Candidates inside a hole: its lowest-left corner, and its left edge on the lines that cut its height in this
// many equal steps (a round hole has no corner a part fits in).
constexpr int HOLE_ROWS = 8;
// No-fit polygon inputs: outlines simplified (Ramer-Douglas-Peucker) from 0.5 mm, the tolerance raised by half
// until at most NFP_MAX_VERTICES are left, and fewer while more than NFP_MAX_PIECES convex pieces remain; at most
// NFP_MAX_POINTS vertices and NFP_MAX_CROSSINGS crossings (evenly picked) per placed part and moving (part, turn).
constexpr double NFP_SIMPLIFY = 500.0;  // µm
constexpr size_t NFP_MAX_VERTICES = 40;
constexpr size_t NFP_MAX_PIECES = 8;
// 1.9.0: with at most NFP_FINE_TYPES part types the outlines keep up to NFP_FINE_VERTICES vertices and
// NFP_FINE_PIECES convex pieces.
constexpr size_t NFP_FINE_TYPES = 48;
constexpr size_t NFP_FINE_VERTICES = 80;
constexpr size_t NFP_FINE_PIECES = 16;
constexpr size_t NFP_MAX_POINTS = 32;
constexpr size_t NFP_MAX_CROSSINGS = 32;
// When some part is not a rectangle, a turn maps where it may be free (Engine::feasible_map) before it makes the
// true-shape candidates of at least NOWHERE_FROM placed parts, or scans at least NOWHERE_FROM_BOX shared ones.
constexpr size_t NOWHERE_FROM = 8;
constexpr size_t NOWHERE_FROM_BOX = 16;
// Its raster (raster.hpp): cells of this side (larger on formats over RASTER_MAX_CELLS cells long), and at most
// this many rows of cells per pattern.
constexpr i64 RASTER_CELL = 2500;  // µm
constexpr i64 RASTER_MAX_CELLS = 4096;
constexpr size_t PATTERN_ROWS = 8;
// No-fit polygon data kept per calculation (it grows with the square of the part types): past it, the least
// recently used is dropped between fills and made again when asked (1.8.0; until 1.7.0 no new pair was made and
// the box fill took over).
constexpr size_t NFP_BYTES = size_t{192} << 20;
// At most this many no-fit sums are built per calculation, a sum built again after it was dropped counted again
// (every job but those of some 200 irregular part types and more stays far below: nest_bench's mixed job builds
// 2,200, 120 types x 10 build 24,400). Past it no new sum is made: a pair without a kept sum gets exact collision
// tests and no proposals (as 1.4.0), and the sheets that follow take the box fill only, as until 1.7.0 past its
// memory bound. A count, never the clock, so the same bytes on every machine. The bound is NFP_BUILDS times the
// preset's work scale (SearchConfig::nfp_builds): a longer search may build more.
constexpr uint64_t NFP_BUILDS = 30000;
// What the no-fit polygons allow for, beyond the simplification errors: the inflated envelopes' round joins (2 µm
// chords) and the rounding of every computed vertex to 1 µm.
constexpr i64 CORE_SLACK = 10;   // µm, taken off the core's growth
constexpr i64 OUTER_SLACK = 8;   // µm, added to the outer one's
// No sheet stop: every new sheet places at least one part, so a fill ends. The engine reads no clock; a caller
// that needs a time limit sets one.
constexpr size_t NO_SHEET_LIMIT = std::numeric_limits<size_t>::max();
constexpr int ROTATIONS[4] = {0, 90, 180, 270};
// Input bounds (docs/input-format.md): every product of µm coordinates and every sum below stays far inside int64/int128.
constexpr double MAX_LENGTH_MM = 1e6;    // a format side, and |coordinate| of a part
constexpr double MAX_SPACING_MM = 1e3;  // also the edge distance
constexpr double MAX_REMNANT_MM = 1e6;
constexpr double MAX_SHEET_COST_M2 = 1e3;  // a sheet's handling cost, in m² of material
constexpr double MAX_THICKNESS_MM = 1e3;
constexpr double MAX_DENSITY_G_CM3 = 100;

enum Strategy { HIGHEST_UTILISATION, PLANNED_START_ORDER, STOCK };
const char* const STRATEGY_NAMES[3] = {"highest_utilisation", "planned_start_order", "stock"};
// The fills of a sheet: bounding-box candidates only (1.4.0), or true-shape candidates as well, each part at the
// lowest-left free spot over its turns (SHAPE) or at the turn whose spot grows the used length least (LENGTH).
// 1.9.0: BEAM, the beam fill of the search (beam.cpp), with a free choice among the next part types; BEAM_ORDERED,
// the same with the parts in the strategy's order (planned-start order).
enum Mode { BOX = 0, SHAPE = 1, LENGTH = 2, BEAM = 3, BEAM_ORDERED = 4 };
constexpr int MODES = 5;

// The search (1.9.0, beam.cpp and squeeze.cpp). Every bound is a count, never the clock.
// The work of one calculation is counted in Engine::work_ (collision tests, no-fit sums, overlap measures, node
// copies; one unit is about 0.04 µs on the development machine). The search runs only while the count is below
// the preset's work limit (SearchConfig::work_limit: work_m million units times the work scale), so the slowest
// input stays inside the preset's time. A work scale over 1 also keeps the squeeze from ending after LAST_TRIES
// failures: it goes back to its best layout and on.
// The plain fill is bounded by counted work too: once it has spent PLAIN_LIMIT, no further no-fit sum is
// made, no feasibility map either, and a part is tested as its box (legal, looser), so the sheets left fill at
// the speed of rectangles. A job of many irregular part types then reaches its result at about the time the
// search ends on other jobs. With more than NFP_FINE_TYPES part types a unit counts PLAIN_MANY tenths: there
// the same counted steps take about twice the time (measured: 34 to 46 M units a second against 57 to 60).
// Compaction: after the search the last sheet's parts slide left and down through the exact test (the no-fit
// outlines keep parts apart by their outline error; the exact test does not), with COMPACT_WORK units of its own.
// SearchConfig::fine: in a squeeze's extra phase, pairs are measured on no-fit polygons of the finest outlines,
// built as they are asked for, the pairs in contact first, until those sums have cost that percent of the extra
// phase's work; the pairs after that keep the calculation's outlines.
// PNC_PATHS (experiment flag): the squeeze's work split over that many paths, the best layout kept.
#ifndef PNC_PATHS
#define PNC_PATHS 1
#endif
// PNC_FINE_MAIN (experiment flag): the same from the squeeze's start, with that percent of the squeeze's own work.
#ifndef PNC_FINE_MAIN
#define PNC_FINE_MAIN 0
#endif
#ifndef PNC_COMPACT
#define PNC_COMPACT 3
#endif
#ifndef PNC_FIDELITY
#define PNC_FIDELITY 130000000
#endif
// Counted units for all the no-fit sums, times the preset's work scale (SearchConfig::fidelity_work); 0: the bound
// by part types.
constexpr uint64_t FIDELITY_WORK = static_cast<uint64_t>(PNC_FIDELITY);
constexpr int COMPACT_PASSES = PNC_COMPACT;  // 0: no compaction
constexpr uint64_t COMPACT_WORK = 15'000'000;
constexpr i64 COMPACT_END = 20;  // µm: the smallest slide
constexpr uint64_t MAP_W = 5;    // work per raster step of a feasibility map, in eighths
constexpr uint64_t BLOCK_W = 5;  // work per run and edge of a part drawn into the raster
constexpr uint64_t GEN_W = 4;    // work per vertex and line of a pair's candidates, in eighths
constexpr uint64_t PLAIN_LIMIT = 700'000'000;
constexpr uint64_t PLAIN_MANY = 20;  // tenths, with more than NFP_FINE_TYPES part types; else 10
// Of the work left after the plain fills, the share of the first strategy (highest utilisation); the rest goes to
// the others. Of a strategy's share, the beam fills take at most BEAM_SHARE percent, the squeeze the rest.
constexpr uint64_t FIRST_SHARE = 65;  // percent
#ifndef PNC_BEAM_SHARE
#define PNC_BEAM_SHARE 30
#endif
constexpr uint64_t BEAM_SHARE = PNC_BEAM_SHARE;   // percent
// The beam fill: widths 1, 2, 4, ... up to BEAM_MAX_WIDTH while the sheet's share of the beam work lasts; the next
// part is any of the first BEAM_TYPES part types in order that still fit (1 under planned-start order).
// PNC_BEAM_WIDTH, PNC_BEAM_TYPES: the two bounds of the beam fill.
#ifndef PNC_BEAM_WIDTH
#define PNC_BEAM_WIDTH 64
#endif
#ifndef PNC_BEAM_TYPES
#define PNC_BEAM_TYPES 3
#endif
constexpr size_t BEAM_MAX_WIDTH = PNC_BEAM_WIDTH;
constexpr size_t BEAM_TYPES = PNC_BEAM_TYPES;
// The skyline of the beam's guide: rows of this height (larger when a format is over SKY_MAX_ROWS rows wide).
constexpr i64 SKY_BAND = 4000;  // µm
constexpr i64 SKY_MAX_ROWS = 512;
// The squeeze: at most this many parts (not counting parts in holes) and the preset's part types
// (SearchConfig::sq_types) move at once; the last sheet and as many sheets before it as stay inside the bounds.
constexpr size_t SQUEEZE_MAX_ITEMS = 400;

// The search's settings that the presets set (2.0.0, the input's `preset` and `seed`, engine.hpp). Until 1.x they
// were compiler flags (PNC_<NAME>, the field's name in capitals); a build that still
// defines one stops here, so that no build differs from its preset unnoticed.
#if defined(PNC_EXPLORE) || defined(PNC_EXPLORE_LATE) || defined(PNC_EXTRA) || defined(PNC_FINE) ||                \
    defined(PNC_STARTS) || defined(PNC_LOSS) || defined(PNC_SAMPLES_GLOBAL) || defined(PNC_SAMPLES_NEAR) ||         \
    defined(PNC_LOAD) || defined(PNC_LOAD_TAIL) || defined(PNC_SQ_TYPES) || defined(PNC_PERSIST) ||                 \
    defined(PNC_DIST_WORK) || defined(PNC_WORK_M) || defined(PNC_CUT_END) || defined(PNC_WORK_SCALE) ||            \
    defined(PNC_LOSS_EXP) || defined(PNC_COMPRESS) || defined(PNC_STAGNATE) || defined(PNC_SWAP) || defined(PNC_SEED)
#error "the presets' settings are input values since 2.0.0 (preset and seed), not compiler flags"
#endif
// Each field's default is the source's value before the presets (what a build with none of those flags did).
struct SearchConfig {
  int explore = 0;         // percent of the squeeze's work for the exploration phase (squeeze.cpp); 0: none
  int explore_late = 0;    // the exploration starts at the first failed try at the smallest cut (1) or where the
                           // squeeze would give up (2) instead of at the start (0)
  int extra = 0;           // percent of the squeeze's own work for an extra phase after it, not counted; 0: none
  int fine = 0;            // percent of the extra phase's work for no-fit polygons of the finest outlines
  int starts = 0;          // percent of the search's work for each further first layout's brief squeeze; 0: none
  int loss = 0;            // the separation's cost of an overlap: bit 1 scaled by the hull areas, bit 2 floored
  int samples_global = 12; // the separation's uniform samples per move
  int samples_near = 12;   // its samples near the part per move
  int load = 0;            // percent of the search's work for loading the full sheets again; 0: none
  int load_tail = 0;       // no load when the last sheet ends before that percent of its length; 0: no gate
  size_t sq_types = 64;    // at most this many part types move in the squeeze
  int persist = 0;         // the squeeze does not give up while it gains (and explores again)
  int dist_work = 0;       // an overlap's distance counts the edges it scanned (1, 2) instead of all its edges (0)
  int work_m = 255;        // the work limit in millions of counted units, before the work scale
  i64 cut_end = 2;         // the squeeze's smallest cut, per mille of the used length
  int work_scale = 1;      // times the work limit, the no-fit build bound and the fidelity work
  int loss_exp = 2;        // with loss bit 1, the scale is (hull area a * hull area b)^(loss_exp / 8)
  int compress = 0;        // percent of the squeeze's work kept for the compression after it; 0: none
  int stagnate = 0;        // percent of a one-sheet squeeze's work without a shorter layout that starts it again
  int swap = 0;            // the exploration's swap: bit 1 the turns too, bit 2 the parts under the new places move,
                           // bit 4 only for a plan of one sheet
  uint64_t seed = 0;       // shifts the squeeze's random stream; 0 is the presets' own stream

  uint64_t work_limit() const { return work_m * 1'000'000ull * work_scale; }
  uint64_t nfp_builds() const { return NFP_BUILDS * work_scale; }
  uint64_t fidelity_work() const { return FIDELITY_WORK * work_scale; }
};

// The presets: the best settings a benchmark of the search found at each time level (about 10, 60 and 600 s on
// one core); what a preset does not set keeps the default.
constexpr SearchConfig fast_preset() {  // 10 s
  SearchConfig c;
  c.explore = 80;
  c.explore_late = 1;
  c.extra = 60;
  c.fine = 50;
  c.starts = 5;
  c.loss = 1;
  c.samples_global = 50;
  c.samples_near = 25;
  c.load = 40;
  c.load_tail = 25;
  c.sq_types = 200;
  return c;
}
constexpr SearchConfig balanced_preset() {  // 60 s
  SearchConfig c;
  c.persist = 1;
  c.dist_work = 2;
  c.work_m = 280;
  c.cut_end = 1;
  c.sq_types = 200;
  c.work_scale = 7;
  c.explore = 80;
  c.explore_late = 1;
  c.loss = 1;
  c.samples_global = 50;
  c.samples_near = 25;
  c.loss_exp = 3;
  return c;
}
constexpr SearchConfig thorough_preset() {  // 600 s
  SearchConfig c;
  c.persist = 1;
  c.dist_work = 2;
  c.work_m = 370;
  c.cut_end = 1;
  c.sq_types = 200;
  c.work_scale = 58;
  c.explore = 100;
  c.explore_late = 1;
  c.loss = 1;
  c.samples_global = 50;
  c.samples_near = 25;
  c.loss_exp = 3;
  c.compress = 20;
  c.stagnate = 30;
  c.swap = 6;
  return c;
}
constexpr size_t PRESET_COUNT = 3;  // 0 fast, 1 balanced, 2 thorough
inline constexpr SearchConfig PRESETS[PRESET_COUNT] = {fast_preset(), balanced_preset(), thorough_preset()};

// The settings of `preset` with `seed`. compute() refuses any other preset first (Status::settings); here it throws.
inline SearchConfig search_config(uint8_t preset, uint64_t seed) {
  if (preset >= PRESET_COUNT) throw std::invalid_argument("preset");
  SearchConfig c = PRESETS[preset];
  c.seed = seed;
  return c;
}

inline i64 to_units(double mm) { return std::llround(mm * UNITS_PER_MM); }

struct Box {
  i64 x0, y0, x1, y1;
};

inline bool overlaps(const Box& a, const Box& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

using Point = std::pair<i64, i64>;

// Paths with their edges indexed by horizontal band (for winding numbers) and, when asked, by vertical band (for
// where a vertical line crosses them).
struct Indexed {
  std::vector<std::pair<Point64, Point64>> edges;
  Box box{0, 0, -1, -1};
  i64 band_h = 1, band_w = 1;
  std::vector<uint32_t> ystart, yedges;  // edges of band k: yedges[ystart[k] .. ystart[k + 1])
  std::vector<uint32_t> xstart, xedges;
};

// One piece of a hole shrunk by half the spacing, in its turn's coordinates.
struct Hole {
  Path64 path;
  Box bounds;
  Indexed index;
  Path64 outline;  // `path` simplified for the inner-fit polygons (counter-clockwise), and its error
  i64 outline_error = 0;
  bool outline_ok = false;
  std::vector<Point> candidates;  // this piece's share of the turn's hole candidates
};

struct Turn {
  i64 w = 0, h = 0;
  Point low{0, 0};   // the turned envelope's bounding-box minimum, moved to (0, 0)
  Paths64 inflated;  // bounding-box minimum of the (uninflated) envelope at (0, 0)
  Box bounds{};      // of `inflated`
  std::vector<Hole> holes;                           // the holes some part of the input could lie in
  std::vector<std::pair<i64, i64>> hole_candidates;  // candidate positions inside them
  // The envelope simplified for the no-fit polygons, counter-clockwise, at (0, 0), and a bound on the distance
  // between the two outlines walked together (so each lies within it of the other); `outline_ok` false when no
  // simple outline was found (the part then has no no-fit polygons).
  Path64 outline;
  i64 outline_error = 0;
  bool outline_ok = false;
  std::vector<Path64> pieces;  // `outline` in convex pieces (empty: use its edge-pair quads)
  // The edges of `inflated`, indexed by horizontal band (winding_of): a point's winding number needs only the
  // edges of its band.
  Indexed index;
  // A box inside the envelope (so inside `inflated`): two such boxes that share area settle a collision.
  Box inner{0, 0, -1, -1};
};

struct Shape {
  bool readable = false;
  bool rect = false;  // the envelope is its own bounding box
  double area = 0;        // of the input envelope minus its holes, in mm²
  double outer_area = 0;  // of the input envelope alone: the order of the instances
  std::vector<std::pair<i64, i64>> points;  // the envelope in µm, as given
  std::array<Turn, 4> turns;
  // The turn repeats an earlier allowed turn (a rectangle at 180°, a square, a ring): the same envelope, outline
  // and holes as point sets, so it proposes the same positions and, a tie going to the earlier turn, never wins.
  std::array<bool, 4> repeat{};
  // The order the turns are tried in (1.9.0): by the turned envelope's centroid, lowest then leftmost (then the
  // turn), so the same part drawn turned by a quarter turn is tried in the same directions on the sheet and a
  // tie between turns no longer depends on the drawing. A rectangle keeps 0, 90, 180, 270 (the bytes of 1.4.0).
  std::array<int, 4> order{0, 1, 2, 3};
};

struct Placed {
  int part;
  i64 x, y;
  int rotation;
  i64 x1;
  int ri = 0;     // index of `rotation` in ROTATIONS
  Paths64 shape;  // the inflated envelope
  Box bounds;
  const Turn* turn = nullptr;
};

struct Filled {
  size_t format = 0;
  std::vector<Placed> placed;
  std::vector<size_t> taken;  // index into the remaining list of each placed instance
  double area = 0;
  double weight = 0;  // sum of area^1.5 of the placed parts: the choice between the two fills of a format
};

}  // namespace pnc
