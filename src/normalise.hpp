// normalise.hpp: odd-angle normalisation (1.6.0).
// Internal to the engine.
//
// Under the 90 setting each part type is turned, before packing, so that its minimum-area bounding rectangle is
// axis-parallel, its holes with it; the fill then turns it in quarter turns as before, and a placement's rotation
// is the quarter turn plus the normalisation angle. Under 180 and 0 (no rotation) nothing is turned: these
// settings keep the drawing's direction on the sheet (grain, brushing).
//
// - The rectangle comes from the convex hull of the envelope at 1 µm (rotating calipers over the hull edges, exact
//   integer projections). A part is turned only when that rectangle is at least MIN_GAIN smaller than the
//   axis-parallel bounding box, so a rectangle, an L drawn square, a disc, a ring or a right triangle drawn on its
//   legs keeps its bytes. Of the rectangle's four side directions the one nearest the x axis is taken: the turn is
//   in (-45°, 45°], rounded to 1e-6°; a turn that rounds to 0 is no turn.
// - The exact turn: the direction is a hull edge (dx, dy) in integers, and a point turns to
//   ((x dx + y dy) / L, (-x dy + y dx) / L), L = sqrt(dx² + dy²), each one IEEE operation. The printed angle is
//   computed with IEEE operations only (no libm), so Linux and Windows give the same bytes.
// - The packed outline holds the exact turned part: the turned points are rounded to 1 µm, the envelope is grown
//   and each hole shrunk by `grow` µm (miter joins), where `grow` covers the 1 µm rounding twice (the points and
//   Clipper2's offset) and the reader's error from turning by the printed (rounded) angle. A reader that turns the
//   drawn part by rotation_deg in floating point and puts its bounding-box minimum at (x_mm, y_mm) therefore gets a
//   part inside the packed one, and the spacing and edge guarantees hold for it as for quarter turns. The reported
//   x_mm, y_mm is that exact part's bounding-box minimum (`low` per quarter turn below), not the packed outline's.
// - Areas (utilisation, ordering) stay the drawn part's: a turn does not change them.
#pragma once

#include <array>
#include <vector>

#include "engine.hpp"
#include "nest_types.hpp"

namespace pnc {
namespace normalise {

// One part type's turn. `micro_deg` is the normalisation angle in 1e-6° (counter-clockwise, in (-45, 45]).
// low_x/low_y[ri]: per quarter turn ROTATIONS[ri], how far the exact turned part's bounding-box minimum lies beyond
// the packed outline's, in µm.
struct Turn {
  bool turned = false;
  // 1.9.0: the part was not a simple polygon at 1 µm as drawn (two edges within 1 µm of each other); it is packed
  // as the outline below, which holds it, at the drawing's own quarter turns (micro_deg 0).
  bool cleaned = false;
  i64 dx = 1, dy = 0;
  i64 micro_deg = 0;
  i64 grow = 0;
  std::array<double, 4> low_x{}, low_y{};
};

// Turns the parts of a 90-setting input in place (when `input.normalise`) and returns each part's turn (empty turns
// under 180 and 0, and with the switch off). A part whose packed outline would not be readable is not turned. A
// hole whose shrunk ring is not one simple ring is left empty (not used: the part is solid there).
//
// Cleaning (1.9.0, every setting): a part that is a simple polygon as drawn (at 1/1024 µm) but not at 1 µm
// (rounding made two of its edges touch or cross) is replaced by the union of its rounded ring (non-zero winding), grown by 2 µm with
// miter joins. A point of the drawn part farther than 0.71 µm from its boundary keeps its winding number under
// the rounding, so the union holds the part eroded by 0.71 µm and the grown outline holds the part: the packed
// outline only grows, never shrinks. It is used when it is one simple ring; else the part does not fit, as before.
std::vector<Turn> run(Input& input);

}  // namespace normalise
}  // namespace pnc
