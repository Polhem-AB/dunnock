/* dunnock: a sheet nesting engine behind a plain C interface.
 *
 * ABI version 6 (2.0.0: the input's preset and seed). The dunnock Python package loads it through ctypes.
 *
 * - No function lets a C++ exception escape; each returns a status (DUNNOCK_OK = 0).
 * - Input: one packed little-endian buffer, version 6 (docs/input-format.md; layout in src/engine.hpp,
 *   read_input). The engine never parses JSON.
 * - Presets (2.0.0): the input's `preset` chooses the search's settings, 0 fast, 1 balanced, 2 thorough (about 10,
 *   60 and 600 s of counted work on one core of the benchmark machine), and its `seed` shifts the squeeze's random
 *   stream (0: the presets' own stream). The same input, preset and seed give the same bytes from one library. The
 *   engine's own code calls only sqrt from libm; Clipper2's round joins call sin, cos, acos and atan2, which C
 *   libraries can round 1 ulp apart (docs/engine.md, "Determinism").
 * - Result: one UTF-8 JSON text, an array of strategy results as docs/engine.md describes them; every double is
 *   written with %.17g. Free it with dunnock_free.
 * - Geometry in integers at 1 µm (Clipper2 Paths64), so the same input gives the same bytes on every run.
 * - One thread. The engine starts none.
 */
#ifndef DUNNOCK_H
#define DUNNOCK_H

#include <stdint.h>

#if defined(_WIN32)
#define DUNNOCK_API __declspec(dllexport)
#else
#define DUNNOCK_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define DUNNOCK_ABI_VERSION 6

#define DUNNOCK_OK 0
#define DUNNOCK_INPUT_MALFORMED 1   /* the buffer is not a version-6 input */
#define DUNNOCK_SETTINGS_INVALID 2  /* spacing, edge distance, rotation, minimum remnant or sheet cost out of bounds, or
                                       a preset other than 0, 1, 2 */
#define DUNNOCK_FORMAT_INVALID 3    /* a format has no area, or a value is not finite */
#define DUNNOCK_INTERNAL_ERROR 4    /* anything else, e.g. out of memory */

DUNNOCK_API int32_t dunnock_abi_version(void);
/* Static JSON: version, source_sha256, dependencies (name=tag@commit, comma-separated), compiler, flags, presets
 * (their names in preset order, comma-separated). Never free it. */
DUNNOCK_API const char* dunnock_build_info(void);

/* highest_utilisation, planned_start_order, then stock only when highest_utilisation uses more sheets of a format
 * than its stock (none = 0). DUNNOCK_OK and *result set, or a status and *result NULL. */
DUNNOCK_API int32_t dunnock_compute(const uint8_t* input, int64_t size, char** result);

DUNNOCK_API void dunnock_free(char* text);

#ifdef __cplusplus
}
#endif

#endif /* DUNNOCK_H */
