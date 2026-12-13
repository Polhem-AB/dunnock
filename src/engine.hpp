// The engine's input and entry point.
//
// Input buffer, little-endian, version 6 (the dunnock package writes it; docs/input-format.md):
//   "PNC1"  u32 version = 6
//   f64 spacing_mm  f64 edge_mm  u32 rotation_step (90: 0/90/180/270°, 180: 0/180°, 0: none)  f64 remnant_min_mm
//   f64 thickness_mm  u8 has_density  f64 density_g_cm3
//   f64 sheet_cost_m2 (each sheet's handling cost in m² of material: the format choice minimises material plus this
//                      per sheet; 0, the default, is material alone; 0 to 1000)
//   u8 normalise (1: under rotation step 90 a part drawn at an odd angle is straightened first, normalise.hpp;
//                 0: the drawing's quarter turns only)
//   u8 search    (1: after the plain fill the counted search runs, beam.cpp and squeeze.cpp; 0: the
//                 plain fill alone)
//   u8 preset    (2.0.0: the search's settings, nest_types.hpp SearchConfig: 0 fast, 1 balanced, 2 thorough; any
//                 other value is refused with status 2)
//   u64 seed     (2.0.0: shifts the squeeze's random stream; 0 is the stream of the presets' seed-0 runs)
//   u32 format_count, then per format:
//     u32 id_bytes  id (UTF-8)  f64 length_mm  f64 width_mm  u8 has_stock  i64 stock_sheets
//   u32 part_count, then per part:
//     u32 id_bytes  id (UTF-8)  u32 count  u8 has_planned  i32 planned_day (days since 1970-01-01)
//     u32 point_count  point_count x (f64 x_mm, f64 y_mm)
//     u32 hole_count, then per hole: u32 point_count  point_count x (f64 x_mm, f64 y_mm)
// A hole is in the same coordinates as the part's points. The buffer ends exactly after the last part.
// Version 6 is version 5 with the version field 6 and `preset` (byte 63) and `seed` (bytes 64 to 71) after
// `search` (byte 62). With `search` 0 neither runs a search; the preset's work scale still bounds the no-fit sums a
// plain fill may build (30,000 times the scale).
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace pnc {

struct Part {
  std::string id;
  std::vector<std::pair<double, double>> points;
  std::vector<std::vector<std::pair<double, double>>> holes;
  uint32_t count = 0;
  bool has_planned = false;
  int32_t planned_day = 0;
};

struct Format {
  std::string id;
  double length_mm = 0, width_mm = 0;
  bool has_stock = false;
  int64_t stock_sheets = 0;
};

struct Input {
  double spacing_mm = 0, edge_mm = 0;
  uint32_t rotation_step = 90;
  double remnant_min_mm = 0, thickness_mm = 0;
  bool has_density = false;
  double density_g_cm3 = 0;
  double sheet_cost_m2 = 0;
  bool normalise = true;
  bool search = true;
  uint8_t preset = 0;  // 0 fast, 1 balanced, 2 thorough (compute refuses any other)
  uint64_t seed = 0;
  std::vector<Format> formats;
  std::vector<Part> parts;
};

enum class Status { ok = 0, malformed = 1, settings = 2, format = 3, internal = 4 };

// Reads the buffer; false when it is not a complete version-6 input.
bool read_input(const uint8_t* data, int64_t size, Input& input);

// Checks the input, then computes the strategies into `json` (an array of strategy result objects).
Status compute(const Input& input, std::string& json);

}  // namespace pnc
