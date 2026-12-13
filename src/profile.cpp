// Development builds only (-DPNC_PROFILE): see profile.hpp.

#include "profile.hpp"

#ifdef PNC_PROFILE
#include <cstdio>
#include <cstdlib>

namespace pnc {

Prof g_prof;

namespace {
const char* const PROF_NAMES[] = {"fill", "fill_shape", "base", "ifp", "gen", "merge", "holes_first", "free_at",
                                  "exact", "intersect", "in_hole", "test", "hint_hit", "inner_hit", "core_hit",
                                  "outer_hit", "win_shared", "win_own", "win_hole", "fails", "fail_tests", "memo_hit",
                                  "nfp_work", "b_sum", "b_grow", "b_pieces", "quick", "gen_points", "base_bytes",
                                  "ref_bytes", "refs", "raster", "map", "map_empty", "skip_part", "b_tested", "evict",
                                  "evicted"};
}  // namespace

long long prof_tune(const char* name, long long value) {
  char key[64];
  std::snprintf(key, sizeof key, "PNC_%s", name);
  const char* text = std::getenv(key);
  return text ? std::atoll(text) : value;
}

void prof_print() {
  for (int k = 0; k < P_KEYS; ++k) {
    if (g_prof.n[k] || g_prof.t[k]) {
      std::fprintf(stderr, "  %-12s %12llu %9.3f s\n", PROF_NAMES[k], static_cast<unsigned long long>(g_prof.n[k]),
                   g_prof.t[k]);
    }
  }
  g_prof = Prof{};
}

}  // namespace pnc
#endif
