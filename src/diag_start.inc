// PNC_DIAG_START only (pack.cpp includes this file at its end): the test-only entry dunnock_compute_from for the
// construction diagnosis. Not in any wheel; the release build compiles none of it.
//
// compute() with one change: after the plain fills, the highest-utilisation plan is the given layout (each part
// accepted by free_at in the given order, else status 5), and the search (beam fill, drawing's order, squeeze)
// runs from it on the default work limit. poses: n x 5 doubles: part index, rotation in degrees (a quarter
// turn), x and y in mm of the turned part's bounding-box minimum, sheet index (0, 1, ...).

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace pnc {

bool Engine::start_from(Strategy strategy, const double* poses, int64_t n) {
  Plan plan;
  std::vector<Grid> grids;
  for (int64_t k = 0; k < n; ++k) {
    const int part = static_cast<int>(poses[k * 5]);
    const int ri = static_cast<int>(std::lround(poses[k * 5 + 1] / 90.0)) & 3;
    const size_t s = static_cast<size_t>(poses[k * 5 + 4]);
    if (part < 0 || static_cast<size_t>(part) >= shapes_.size() || !shapes_[part].readable) return false;
    while (plan.sheets.size() <= s) {
      plan.sheets.emplace_back();
      plan.sheets.back().format = 0;
      grids.emplace_back(length_[0], width_[0], cell_size(0));
    }
    Filled& filled = plan.sheets[s];
    const Turn& turn = shapes_[part].turns[ri];
    const i64 x = static_cast<i64>(std::llround(poses[k * 5 + 2] * 1000.0));
    const i64 y = static_cast<i64>(std::llround(poses[k * 5 + 3] * 1000.0));
    Placed spot{};
    uint32_t hint = UINT32_MAX;
    if (x <= edge_ || y <= edge_ || x + turn.w >= length_[0] - edge_ || y + turn.h >= width_[0] - edge_) return false;
    if (!free_at(filled.placed, grids[s], 0, static_cast<size_t>(part) * 4 + static_cast<size_t>(ri), turn, x, y, spot,
                 hint)) {
      return false;
    }
    spot.part = part;
    spot.rotation = ROTATIONS[ri];
    spot.ri = ri;
    spot.turn = &turn;
    grids[s].add(static_cast<uint32_t>(filled.placed.size()), spot.bounds);
    filled.placed.push_back(std::move(spot));
    filled.taken.push_back(static_cast<size_t>(k));
    const double a = shapes_[part].area;
    filled.area += a;
    filled.weight += a * std::sqrt(a);
  }
  // The emptiest sheet last, as the fills leave it.
  std::stable_sort(plan.sheets.begin(), plan.sheets.end(), [](const Filled& a, const Filled& b) { return a.area > b.area; });
  plans_[strategy] = std::move(plan);
  return true;
}

}  // namespace pnc

extern "C" __attribute__((visibility("default"))) int32_t dunnock_compute_from(const uint8_t* input, int64_t size,
                                                                             const double* poses, int64_t n,
                                                                             char** result) {
  using namespace pnc;
  if (!result) return 1;
  *result = nullptr;
  try {
    Input parsed;
    if (!read_input(input, size, parsed)) return 1;
    if (parsed.preset >= PRESET_COUNT) return 2;
    Input turned = parsed;
    std::vector<normalise::Turn> turns = normalise::run(turned);
    Engine engine(turned, &parsed, std::move(turns));
    engine.plain(HIGHEST_UTILISATION);
    engine.plain(PLANNED_START_ORDER);
    if (!engine.start_from(HIGHEST_UTILISATION, poses, n)) return 5;
    const uint64_t limit = PNC_TUNE_AS(WORK_LIMIT, engine.preset_work_limit());
    if (engine.searches() && engine.work_now() < limit) engine.improve(HIGHEST_UTILISATION, limit);
    std::string json = "[" + engine.json(HIGHEST_UTILISATION, nullptr) + "]";
    char* text = static_cast<char*>(std::malloc(json.size() + 1));
    if (!text) return 4;
    std::memcpy(text, json.c_str(), json.size() + 1);
    *result = text;
    return 0;
  } catch (...) {
    return 4;
  }
}
