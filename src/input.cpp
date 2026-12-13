// The input buffer (layout in engine.hpp; the dunnock package writes it).

#include <cstring>
#include <string>

#include "engine.hpp"

namespace pnc {

namespace {
// Well-formed UTF-8 (RFC 3629): no overlong forms, no surrogates, nothing above U+10FFFF. The ids go into the
// JSON result as they are, so anything else would make the result unreadable.
bool valid_utf8(const unsigned char* s, size_t n) {
  size_t i = 0;
  while (i < n) {
    const unsigned char c = s[i];
    size_t extra;
    uint32_t cp;
    if (c < 0x80) {
      ++i;
      continue;
    } else if ((c & 0xE0) == 0xC0) {
      extra = 1;
      cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
      extra = 2;
      cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
      extra = 3;
      cp = c & 0x07;
    } else {
      return false;
    }
    if (n - i <= extra) return false;
    for (size_t k = 1; k <= extra; ++k) {
      if ((s[i + k] & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (s[i + k] & 0x3F);
    }
    static const uint32_t smallest[4] = {0, 0x80, 0x800, 0x10000};
    if (cp < smallest[extra] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    i += extra + 1;
  }
  return true;
}

struct Reader {
  const uint8_t* p;
  const uint8_t* end;
  bool ok = true;

  template <typename T>
  T take() {
    T v{};
    if (static_cast<size_t>(end - p) < sizeof(T)) {
      ok = false;
      return v;
    }
    std::memcpy(&v, p, sizeof(T));  // the supported platforms are little-endian
    p += sizeof(T);
    return v;
  }

  std::string text() {
    const uint32_t n = take<uint32_t>();
    if (!ok || static_cast<size_t>(end - p) < n) {
      ok = false;
      return {};
    }
    if (!valid_utf8(p, n)) {
      ok = false;
      return {};
    }
    std::string s(reinterpret_cast<const char*>(p), n);
    p += n;
    return s;
  }
};

}  // namespace

bool read_input(const uint8_t* data, int64_t size, Input& input) {
  if (!data || size < 8 || std::memcmp(data, "PNC1", 4) != 0) return false;
  Reader r{data + 4, data + size};
  if (r.take<uint32_t>() != 6) return false;
  input.spacing_mm = r.take<double>();
  input.edge_mm = r.take<double>();
  input.rotation_step = r.take<uint32_t>();
  input.remnant_min_mm = r.take<double>();
  input.thickness_mm = r.take<double>();
  input.has_density = r.take<uint8_t>() != 0;
  input.density_g_cm3 = r.take<double>();
  input.sheet_cost_m2 = r.take<double>();
  const uint8_t normalise = r.take<uint8_t>(), search = r.take<uint8_t>();
  if (normalise > 1 || search > 1) return false;
  input.normalise = normalise != 0;
  input.search = search != 0;
  input.preset = r.take<uint8_t>();  // compute() checks it (status 2)
  input.seed = r.take<uint64_t>();
  const uint32_t formats = r.take<uint32_t>();
  for (uint32_t i = 0; r.ok && i < formats; ++i) {
    Format f;
    f.id = r.text();
    f.length_mm = r.take<double>();
    f.width_mm = r.take<double>();
    f.has_stock = r.take<uint8_t>() != 0;
    f.stock_sheets = r.take<int64_t>();
    input.formats.push_back(std::move(f));
  }
  const uint32_t parts = r.ok ? r.take<uint32_t>() : 0;
  for (uint32_t i = 0; r.ok && i < parts; ++i) {
    Part part;
    part.id = r.text();
    part.count = r.take<uint32_t>();
    part.has_planned = r.take<uint8_t>() != 0;
    part.planned_day = r.take<int32_t>();
    const uint32_t points = r.take<uint32_t>();
    if (!r.ok || static_cast<size_t>(r.end - r.p) / 16 < points) return false;
    part.points.reserve(points);
    for (uint32_t k = 0; k < points; ++k) {
      const double x = r.take<double>();
      const double y = r.take<double>();
      part.points.emplace_back(x, y);
    }
    const uint32_t holes = r.take<uint32_t>();
    if (!r.ok || static_cast<size_t>(r.end - r.p) / 4 < holes) return false;
    part.holes.reserve(holes);
    for (uint32_t h = 0; h < holes; ++h) {
      const uint32_t ring_points = r.take<uint32_t>();
      if (!r.ok || static_cast<size_t>(r.end - r.p) / 16 < ring_points) return false;
      std::vector<std::pair<double, double>> ring;
      ring.reserve(ring_points);
      for (uint32_t k = 0; k < ring_points; ++k) {
        const double x = r.take<double>();
        const double y = r.take<double>();
        ring.emplace_back(x, y);
      }
      part.holes.push_back(std::move(ring));
    }
    input.parts.push_back(std::move(part));
  }
  return r.ok && r.p == r.end;
}

}  // namespace pnc
