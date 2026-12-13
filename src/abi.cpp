// The C interface (include/dunnock.h): no exception crosses it.

#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

#include "engine.hpp"
#include "dunnock.h"

#ifndef DUNNOCK_VERSION
#define DUNNOCK_VERSION "0.0.0"
#endif
#ifndef DUNNOCK_SOURCE_SHA256
#define DUNNOCK_SOURCE_SHA256 "unknown"
#endif
#ifndef DUNNOCK_DEPENDENCIES
#define DUNNOCK_DEPENDENCIES "unknown"
#endif
#ifndef DUNNOCK_FLAGS
#define DUNNOCK_FLAGS "unknown"
#endif

#define DUNNOCK_STR2(x) #x
#define DUNNOCK_STR(x) DUNNOCK_STR2(x)
#if defined(__clang__)
#define DUNNOCK_COMPILER "clang " __clang_version__
#elif defined(__GNUC__)
#define DUNNOCK_COMPILER "gcc " DUNNOCK_STR(__GNUC__) "." DUNNOCK_STR(__GNUC_MINOR__) "." DUNNOCK_STR(__GNUC_PATCHLEVEL__)
#else
#define DUNNOCK_COMPILER "unknown"
#endif

extern "C" {

int32_t dunnock_abi_version(void) { return DUNNOCK_ABI_VERSION; }

const char* dunnock_build_info(void) {
  return "{\"version\":\"" DUNNOCK_VERSION "\",\"source_sha256\":\"" DUNNOCK_SOURCE_SHA256 "\",\"dependencies\":\"" DUNNOCK_DEPENDENCIES
         "\",\"compiler\":\"" DUNNOCK_COMPILER "\",\"flags\":\"" DUNNOCK_FLAGS "\",\"presets\":\"fast,balanced,thorough\"}";
}

int32_t dunnock_compute(const uint8_t* input, int64_t size, char** result) {
  if (!result) return DUNNOCK_INPUT_MALFORMED;
  *result = nullptr;
  try {
    pnc::Input parsed;
    if (!pnc::read_input(input, size, parsed)) return DUNNOCK_INPUT_MALFORMED;
    std::string json;
    const pnc::Status status = pnc::compute(parsed, json);
    if (status != pnc::Status::ok) return static_cast<int32_t>(status);
    char* text = static_cast<char*>(std::malloc(json.size() + 1));
    if (!text) return DUNNOCK_INTERNAL_ERROR;
    std::memcpy(text, json.c_str(), json.size() + 1);
    *result = text;
    return DUNNOCK_OK;
  } catch (...) {
    return DUNNOCK_INTERNAL_ERROR;
  }
}

void dunnock_free(char* text) { std::free(text); }

}  // extern "C"
