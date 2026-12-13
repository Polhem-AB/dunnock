// The result JSON (docs/engine.md, "Output"): every double with %.17g, a whole number with ".0".

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "nest_engine.hpp"

namespace pnc {

namespace {

void put_double(std::string& out, double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.17g", v);
  out += buf;
  if (!std::strpbrk(buf, ".eE")) out += ".0";  // stays a float for the reader
}

void put_kg(std::string& out, bool has, double v) {
  if (has) put_double(out, v);
  else out += "null";
}

void put_string(std::string& out, const std::string& s) {
  out += '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  out += '"';
}

}  // namespace

bool Engine::kg(double area_mm2, double& out) const {
  if (!in_.has_density) return false;
  out = area_mm2 * in_.thickness_mm * in_.density_g_cm3 / 1e6;
  return true;
}

std::string Engine::result(Strategy strategy, const std::vector<Filled>& filled,
                           const std::vector<int>& not_fitted) const {
  std::map<std::string, std::vector<size_t>> order_sheets;
  std::vector<i64> used(in_.formats.size(), 0);
  double total_sheet = 0, total_part = 0;
  std::string sheets = "[";
  for (size_t i = 0; i < filled.size(); ++i) {
    const Filled& sheet = filled[i];
    const Format& f = in_.formats[sheet.format];
    used[sheet.format] += 1;
    total_sheet += sheet_area(sheet.format);
    total_part += sheet.area;
    if (i) sheets += ',';
    sheets += "{\"format_id\":";
    put_string(sheets, f.id);
    sheets += ",\"length_mm\":";
    put_double(sheets, f.length_mm);
    sheets += ",\"width_mm\":";
    put_double(sheets, f.width_mm);
    sheets += ",\"placements\":[";
    for (size_t k = 0; k < sheet.placed.size(); ++k) {
      const Placed& p = sheet.placed[k];
      const std::string& op = in_.parts[p.part].id;
      auto& on = order_sheets[op];
      if (on.empty() || on.back() != i + 1) on.push_back(i + 1);
      if (k) sheets += ',';
      sheets += "{\"part_id\":";
      put_string(sheets, op);
      const normalise::Turn* turn =
          turns_.empty() || !(turns_[p.part].turned || turns_[p.part].cleaned) ? nullptr : &turns_[p.part];
      if (turn && turn->cleaned) {
        // A cleaned part (normalise.hpp): the drawn part's bounding-box minimum inside the packed outline, at the
        // quarter turn.
        const int ri = p.rotation / 90;
        sheets += ",\"x_mm\":";
        put_double(sheets, (static_cast<double>(p.x) + turn->low_x[ri]) / UNITS_PER_MM);
        sheets += ",\"y_mm\":";
        put_double(sheets, (static_cast<double>(p.y) + turn->low_y[ri]) / UNITS_PER_MM);
        sheets += ",\"rotation_deg\":" + std::to_string(p.rotation) + "}";
        continue;
      }
      if (!turn) {
        sheets += ",\"x_mm\":";
        put_double(sheets, static_cast<double>(p.x) / UNITS_PER_MM);
        sheets += ",\"y_mm\":";
        put_double(sheets, static_cast<double>(p.y) / UNITS_PER_MM);
        sheets += ",\"rotation_deg\":" + std::to_string(p.rotation) + "}";
        continue;
      }
      // A turned part (normalise.hpp): the exact turned part's bounding-box minimum, and the quarter turn plus the
      // normalisation angle, in [0, 360) at 1e-6°.
      const int ri = p.rotation / 90;
      sheets += ",\"x_mm\":";
      put_double(sheets, (static_cast<double>(p.x) + turn->low_x[ri]) / UNITS_PER_MM);
      sheets += ",\"y_mm\":";
      put_double(sheets, (static_cast<double>(p.y) + turn->low_y[ri]) / UNITS_PER_MM);
      i64 micro = static_cast<i64>(p.rotation) * 1000000 + turn->micro_deg;
      if (micro < 0) micro += 360000000;
      sheets += ",\"rotation_deg\":";
      put_double(sheets, static_cast<double>(micro) / 1e6);
      sheets += "}";
    }
    sheets += "],\"utilisation\":";
    put_double(sheets, utilisation(sheet));
    sheets += '}';
  }
  sheets += ']';

  bool has_remnant = false;
  double remnant_length = 0, remnant_width = 0;
  if (!filled.empty()) {
    const Filled& last = filled.back();
    i64 end = 0;
    for (const auto& p : last.placed) end = std::max(end, p.x1);
    const i64 strip = length_[last.format] - end;
    if (strip >= remnant_min_ && strip > 0) {
      has_remnant = true;
      remnant_length = static_cast<double>(strip) / UNITS_PER_MM;
      remnant_width = in_.formats[last.format].width_mm;
    }
  }
  const double remnant_area = has_remnant ? remnant_length * remnant_width : 0.0;

  std::vector<uint32_t> counts(in_.parts.size(), 0);
  for (int part : not_fitted) counts[part] += 1;
  std::string missing = "[";
  bool any_missing = false;
  for (size_t p = 0; p < counts.size(); ++p) {
    if (!counts[p]) continue;
    if (any_missing) missing += ',';
    any_missing = true;
    missing += "{\"part_id\":";
    put_string(missing, in_.parts[p].id);
    missing += ",\"count\":" + std::to_string(counts[p]) + "}";
  }
  missing += ']';

  const char* stock_status = "stock_suffices";
  if (any_missing) {
    stock_status = "parts_do_not_fit";
  } else {
    for (size_t f = 0; f < used.size(); ++f) {
      const i64 stock = in_.formats[f].has_stock ? in_.formats[f].stock_sheets : 0;
      if (used[f] > 0 && used[f] > stock) stock_status = "must_order";
    }
  }

  const double net = total_sheet - remnant_area;
  double v = 0;
  std::string out = "{\"strategy\":\"";
  out += STRATEGY_NAMES[strategy];
  out += "\",\"sheets\":" + sheets + ",\"utilisation\":";
  put_double(out, net > 0 ? total_part / net : 0.0);
  out += ",\"sheet_kg\":";
  bool has = kg(total_sheet, v);
  put_kg(out, has, v);
  out += ",\"waste_kg\":";
  has = kg(std::max(net - total_part, 0.0), v);
  put_kg(out, has, v);
  out += ",\"remnant\":";
  if (has_remnant) {
    out += "{\"length_mm\":";
    put_double(out, remnant_length);
    out += ",\"width_mm\":";
    put_double(out, remnant_width);
    out += ",\"kg\":";
    has = kg(remnant_area, v);
    put_kg(out, has, v);
    out += '}';
  } else {
    out += "null";
  }
  out += ",\"part_sheets\":{";
  bool first = true;
  for (const auto& [op, on] : order_sheets) {
    if (!first) out += ',';
    first = false;
    put_string(out, op);
    out += ":[";
    for (size_t k = 0; k < on.size(); ++k) {
      if (k) out += ',';
      out += std::to_string(on[k]);
    }
    out += ']';
  }
  out += "},\"not_fitted\":" + missing + ",\"stock_status\":\"" + stock_status + "\"}";
  return out;
}

}  // namespace pnc
