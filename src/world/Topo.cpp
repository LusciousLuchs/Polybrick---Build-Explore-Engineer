#include "world/Topo.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>

#include "core/util/Json.hpp"
#include "core/util/Utf8Path.hpp"

namespace pb::world {

namespace {
const char* kFamilyIds[kTopoFamilies] = {"rolling", "hills", "highlands", "mountains", "canyon", "karst"};

double cubic(double p0, double p1, double p2, double p3, double t) {
  return p1 + 0.5 * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
}
}  // namespace

const char* topoFamilyId(TopoFamily f) { return int(f) < kTopoFamilies ? kFamilyIds[int(f)] : "?"; }

bool topoFamilyFromId(const std::string& id, TopoFamily& out) {
  for (int i = 0; i < kTopoFamilies; ++i)
    if (id == kFamilyIds[i]) {
      out = TopoFamily(i);
      return true;
    }
  return false;
}

double TopoPatch::sample(double u, double v) const {
  if (size <= 0) return 0;
  const double maxc = double(size - 1);
  u = std::clamp(u, 0.0, maxc);
  v = std::clamp(v, 0.0, maxc);
  const int iu = std::min(int(u), size - 2), iv = std::min(int(v), size - 2);
  const double tu = u - iu, tv = v - iv;
  auto px = [&](int x, int z) {
    x = std::clamp(x, 0, size - 1);
    z = std::clamp(z, 0, size - 1);
    return double(h[std::size_t(z) * std::size_t(size) + std::size_t(x)]) / 65535.0;
  };
  double rows[4];
  for (int k = 0; k < 4; ++k) {
    const int z = iv - 1 + k;
    rows[k] = cubic(px(iu - 1, z), px(iu, z), px(iu + 1, z), px(iu + 2, z), tu);
  }
  return std::clamp(cubic(rows[0], rows[1], rows[2], rows[3], tv), 0.0, 1.0);
}

bool TopoLibrary::load(const std::string& dir, std::string& errors) {
  patches_.clear();
  for (auto& f : byFamily_) f.clear();
  const auto base = u8path(dir);
  std::error_code ec;
  if (!std::filesystem::exists(base / "patches.json", ec)) return true;
  json::Document doc;
  if (!doc.loadFile(u8string(base / "patches.json"), errors)) return false;
  bool ok = true;
  for (json::Value p : doc.root().get("patches").items()) {
    TopoPatch t;
    t.id = p.str("id");
    t.name = p.str("name", t.id);
    t.place = p.str("place");
    t.size = int(p.integer("size", 256));
    t.metresPerPixel = float(p.number("metresPerPixel", 30));
    t.lowM = float(p.number("lowM", 0));
    t.highM = float(p.number("highM", 0));
    if (!topoFamilyFromId(p.str("family"), t.family)) {
      errors += dir + "/patches.json: " + t.id + " has no known family\n";
      ok = false;
      continue;
    }
    if (t.id.empty() || t.size < 8 || t.size > 4096) {
      errors += dir + "/patches.json: a patch has no id or a bad size\n";
      ok = false;
      continue;
    }
    std::ifstream in(base / u8path(t.id + ".r16"), std::ios::binary);
    t.h.resize(std::size_t(t.size) * std::size_t(t.size));
    std::vector<unsigned char> raw(t.h.size() * 2);
    if (!in.read(reinterpret_cast<char*>(raw.data()), std::streamsize(raw.size()))) {
      errors += dir + "/" + t.id + ".r16: missing or short\n";
      ok = false;
      continue;
    }
    for (std::size_t i = 0; i < t.h.size(); ++i) t.h[i] = std::uint16_t(raw[2 * i] | (raw[2 * i + 1] << 8));
    byFamily_[std::size_t(t.family)].push_back(int(patches_.size()));
    patches_.push_back(std::move(t));
  }
  return ok;
}

double topoDropHeight(const TopoLibrary& lib, const TopoDrop& d, double dx, double dz, double spacing) {
  const TopoPatch& p = lib.patches()[std::size_t(d.patch)];
  // Footprint coordinates, -1..1 across the square two spacings wide, then turned and mirrored.
  double a = dx / spacing, b = dz / spacing;
  if (d.turn & 4) a = -a;
  for (int k = 0; k < (d.turn & 3); ++k) {
    const double t = a;
    a = -b;
    b = t;
  }
  const double h = (p.sample(d.u + a * d.radiusPx, d.v + b * d.radiusPx) - d.lo) / std::max(1e-6, d.hi - d.lo);
  return d.amplitude * std::clamp(h, 0.0, 1.0);
}

void topoFitDrop(const TopoLibrary& lib, TopoDrop& d) {
  if (d.patch < 0) return;
  const TopoPatch& p = lib.patches()[std::size_t(d.patch)];
  double lo = 1, hi = 0;
  constexpr int n = 14;
  for (int i = 0; i <= n; ++i)
    for (int j = 0; j <= n; ++j) {
      const double v = p.sample(d.u + (2.0 * i / n - 1) * d.radiusPx, d.v + (2.0 * j / n - 1) * d.radiusPx);
      lo = std::min(lo, v);
      hi = std::max(hi, v);
    }
  d.lo = lo;
  d.hi = std::max(hi, lo + 0.02);  // a nearly flat window stays nearly flat
}

}  // namespace pb::world
