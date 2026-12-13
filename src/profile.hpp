// profile.hpp: per-phase counters and timers for development builds (-DPNC_PROFILE), printed to stderr after a
// calculation. Without the flag every macro is empty and nothing here is compiled.
#pragma once

#ifdef PNC_PROFILE
#include <chrono>
#include <cstdint>

namespace pnc {

struct Prof {
  uint64_t n[48] = {};
  double t[48] = {};
};
extern Prof g_prof;
enum ProfKey { P_FILL, P_FILL_SHAPE, P_BASE, P_IFP, P_GEN, P_MERGE, P_HOLES_FIRST, P_FREE, P_EXACT, P_INTERSECT,
               P_IN_HOLE, P_TEST, P_HINT, P_INNER, P_CORE, P_OUTER, P_WIN_SHARED, P_WIN_OWN, P_WIN_HOLE, P_FAILS,
               P_FAIL_TESTS, P_MEMO_HIT, P_WORK, P_B_SUM, P_B_GROW, P_B_PIECES, P_QUICK, P_GENPTS, P_BASE_BYTES,
               P_REF_BYTES, P_REFS, P_RASTER, P_MAP, P_MAP_EMPTY, P_SKIP_PART, P_B_TESTED, P_EVICT, P_EVICTED,
               P_KEYS };
struct ProfTimer {
  int k;
  std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  explicit ProfTimer(int key) : k(key) { g_prof.n[k] += 1; }
  ~ProfTimer() { g_prof.t[k] += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }
};
void prof_print();

}  // namespace pnc

#define PNC_TIME(k) ProfTimer prof_timer_##k(k)
#define PNC_COUNT(k, v) (g_prof.n[k] += (v))
// A development knob: the environment variable PNC_<name>, else the constant (the wheels read no environment).
namespace pnc {
long long prof_tune(const char* name, long long value);
}
#define PNC_TUNE(name) (static_cast<decltype(name)>(pnc::prof_tune(#name, static_cast<long long>(name))))
// The same for a preset's value (SearchConfig), under the name of the constant it replaced: PNC_<name>, else `value`.
#define PNC_TUNE_AS(name, value) (static_cast<decltype(value)>(pnc::prof_tune(#name, static_cast<long long>(value))))
#define PNC_ONLY(statement) statement
#else
#define PNC_TUNE(name) (name)
#define PNC_TUNE_AS(name, value) (value)
#define PNC_ONLY(statement) ((void)0)
#define PNC_TIME(k) ((void)0)
#define PNC_COUNT(k, v) ((void)0)
#endif
