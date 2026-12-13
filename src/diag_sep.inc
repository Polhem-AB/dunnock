// PNC_DIAG_SEP only (squeeze.cpp includes this file at its end): the test-only entry dunnock_diag_separate for
// the separation diagnosis. Not in any wheel; the release build compiles none of it.
//
// From a given layout on one sheet of the input's first format (the strip, its length fixed) the squeeze's own
// separate() runs, then rebuild() (the exact test). A separate() that gives up (its strikes) is called again from
// the layout of least overlap it reached, with the weights kept, after two large parts of different types change
// places (swap_large: the counterpart of the disruption of Sparrow's exploration phase), until the wall time
// passes; no cut, no kick. When separate() ends at zero overlap but the exact test refuses a placement, two parts change places
// (swap_two, as the squeeze does after a failed try) and the separation goes on.
//
// poses: n x 4 doubles: part index, rotation in degrees (0/90/180/270), x and y in mm of the turned part's
// bounding-box minimum (the result JSON's x_mm and y_mm without normalisation).

namespace {
std::chrono::steady_clock::time_point g_diag_deadline;
bool g_diag_on = false;
bool diag_late() { return g_diag_on && std::chrono::steady_clock::now() >= g_diag_deadline; }
}  // namespace

int32_t Squeezer::diag(const uint8_t* input, int64_t size, const double* poses, int64_t n, double seconds,
                       uint64_t seed, char** result) {
  using clock = std::chrono::steady_clock;
  Input parsed;
  if (!read_input(input, size, parsed) || parsed.formats.empty()) return 1;
  if (parsed.preset >= PRESET_COUNT) return 2;
  const auto t_setup = clock::now();
  Input turned = parsed;
  std::vector<normalise::Turn> turns = normalise::run(turned);
  Engine E(turned, &parsed, std::move(turns));
  E.plain_phase_ = false;
  Engine::Plan plan;
  plan.sheets.emplace_back();
  Filled& sheet = plan.sheets.back();
  sheet.format = 0;
  for (int64_t k = 0; k < n; ++k) {
    const int part = static_cast<int>(poses[k * 4]);
    const int ri = static_cast<int>(std::lround(poses[k * 4 + 1] / 90.0)) & 3;
    if (part < 0 || static_cast<size_t>(part) >= E.shapes_.size()) return 1;
    const Turn& t = E.shapes_[part].turns[ri];
    Placed spot{};
    spot.part = part;
    spot.ri = ri;
    spot.rotation = ROTATIONS[ri];
    spot.x = static_cast<i64>(std::llround(poses[k * 4 + 2] * 1000.0));
    spot.y = static_cast<i64>(std::llround(poses[k * 4 + 3] * 1000.0));
    spot.x1 = spot.x + t.w;
    spot.turn = &t;
    spot.bounds = Box{t.bounds.x0 + spot.x, t.bounds.y0 + spot.y, t.bounds.x1 + spot.x, t.bounds.y1 + spot.y};
    sheet.placed.push_back(std::move(spot));
  }
  Squeezer q(E, plan);
  q.state += seed * 0xbf58476d1ce4e5b9ull;
  if (!q.build(true)) return 1;
  const double setup_s = std::chrono::duration<double>(clock::now() - t_setup).count();
  const auto t0 = clock::now();
  g_diag_deadline = t0 + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(seconds));
  g_diag_on = true;
  bool success = false;
  double to_success = -1;
  int calls = 0, refused = 0, disrupted = 0;
  while (!diag_late()) {
    const bool apart = q.separate(std::numeric_limits<uint64_t>::max(), calls > 0);
    ++calls;
    if (apart) {
      if (q.rebuild()) {
        success = true;
        to_success = std::chrono::duration<double>(clock::now() - t0).count();
        break;
      }
      ++refused;
      q.swap_two();
    } else if (!diag_late()) {
      ++disrupted;
      q.swap_large();  // as Sparrow's exploration disrupts after a failed separation (two large items swap)
    }
  }
  g_diag_on = false;
  const double elapsed = std::chrono::duration<double>(clock::now() - t0).count();
  const double total = q.collect();  // unweighted: the sum of the overlapping pairs' depths, µm
  std::string out = "{\"success\":";
  out += success ? "true" : "false";
  char buf[512];
  std::snprintf(buf, sizeof buf,
                ",\"seconds_to_success\":%.6f,\"seconds\":%.6f,\"setup_seconds\":%.6f,\"separate_calls\":%d,"
                "\"exact_refused\":%d,\"disrupted\":%d,\"overlap_pairs\":%zu,\"overlap_at_end_mm\":%.6f,\"n_energy\":%llu,"
                "\"n_depth\":%llu,\"n_dist\":%llu,\"n_moves\":%llu,\"n_rounds\":%llu,\"work\":%llu,\"poses\":[",
                to_success, elapsed, setup_s, calls, refused, disrupted, q.hits.size(), total / 1000.0,
                static_cast<unsigned long long>(q.n_energy), static_cast<unsigned long long>(q.n_depth),
                static_cast<unsigned long long>(q.n_dist), static_cast<unsigned long long>(q.n_moves),
                static_cast<unsigned long long>(q.n_rounds), static_cast<unsigned long long>(E.work()));
  out += buf;
  for (size_t i = 0; i < q.items.size(); ++i) {
    const Item& item = q.items[i];
    std::snprintf(buf, sizeof buf, "%s[%d,%d,%.3f,%.3f]", i ? "," : "", item.part, ROTATIONS[item.ri],
                  static_cast<double>(item.x) / 1000.0, static_cast<double>(item.y) / 1000.0);
    out += buf;
  }
  out += "]}";
  char* text = static_cast<char*>(std::malloc(out.size() + 1));
  if (!text) return 4;
  std::memcpy(text, out.c_str(), out.size() + 1);
  *result = text;
  return 0;
}

}  // namespace pnc

extern "C" __attribute__((visibility("default"))) int32_t dunnock_diag_separate(
    const uint8_t* input, int64_t size, const double* poses, int64_t n, double seconds, uint64_t seed,
    char** result) {
  if (!result) return 1;
  *result = nullptr;
  try {
    return pnc::Squeezer::diag(input, size, poses, n, seconds, seed, result);
  } catch (...) {
    return 4;
  }
}

namespace pnc {
