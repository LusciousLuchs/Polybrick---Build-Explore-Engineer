// Real-world terrain: patches of real elevation (data/world/topo, baked by tools/bake_topo.py from the open Terrain
// Tiles dataset) that the world generator scatters over the land, scaled down to brick size, so hills, glens, mesas
// and ranges have the shapes real ones have.
//
// A layer of patches is laid on a square grid of "drops" `spacing` metres apart. Each drop takes a patch, a turn and a
// mirroring, a height and a spot in the patch, all from the seed; it covers the square two spacings across round it,
// fading out to its edges (a tent), so every point is covered by four drops whose weights add up to one and no
// patch's own edge ever shows.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace pb::world {

enum class TopoFamily : std::uint8_t { Rolling, Hills, Highlands, Mountains, Canyon, Karst, Count };
inline constexpr int kTopoFamilies = int(TopoFamily::Count);
const char* topoFamilyId(TopoFamily f);  // "rolling", ...
bool topoFamilyFromId(const std::string& id, TopoFamily& out);

struct TopoPatch {
  std::string id, name, place;
  TopoFamily family = TopoFamily::Rolling;
  int size = 0;
  float metresPerPixel = 0, lowM = 0, highM = 0;
  std::vector<std::uint16_t> h;  // size x size, rows north to south
  // Height 0..1 at pixel (u, v) (fractional), smooth (Catmull-Rom), clamped to the patch.
  double sample(double u, double v) const;
};

class TopoLibrary {
 public:
  // Reads dir/patches.json and the .r16 files it names. A missing patches.json is not an error (no patches).
  bool load(const std::string& dir, std::string& errors);
  bool empty() const { return patches_.empty(); }
  const std::vector<TopoPatch>& patches() const { return patches_; }
  const std::vector<int>& family(TopoFamily f) const { return byFamily_[std::size_t(f)]; }

 private:
  std::vector<TopoPatch> patches_;
  std::array<std::vector<int>, kTopoFamilies> byFamily_;
};

// One drop of a layer: which patch, how it's laid, and how high (metres at the patch's top).
struct TopoDrop {
  int patch = -1;      // -1: nothing here
  int turn = 0;        // 0..7: quarter turns, +4 mirrored
  double u = 0, v = 0; // the patch pixel at the drop's centre
  double radiusPx = 0; // pixels from the centre to the footprint's edge
  double lo = 0, hi = 1; // the patch's lowest and highest (0..1) inside the footprint: they map to 0 and amplitude
  double amplitude = 0;
};

// Height in metres at world (mx, mz) from a layer of drops `spacing` metres apart. `drop(i, j)` decides each drop.
template <class DropFn>
double topoLayer(const TopoLibrary& lib, double mx, double mz, double spacing, DropFn&& drop);

// Finds the drop's lo and hi (call once, when making a drop).
void topoFitDrop(const TopoLibrary& lib, TopoDrop& d);

// ---- implementation of the template ----
double topoDropHeight(const TopoLibrary& lib, const TopoDrop& d, double dx, double dz, double spacing);

template <class DropFn>
double topoLayer(const TopoLibrary& lib, double mx, double mz, double spacing, DropFn&& drop) {
  if (lib.empty()) return 0;
  const double gx = mx / spacing, gz = mz / spacing;
  const double fi = std::floor(gx), fj = std::floor(gz);
  const double fx = gx - fi, fz = gz - fj;
  double sum = 0, wsum = 0;
  for (int a = 0; a < 2; ++a)
    for (int b = 0; b < 2; ++b) {
      const std::int64_t i = std::int64_t(fi) + a, j = std::int64_t(fj) + b;
      double w = (a ? fx : 1 - fx) * (b ? fz : 1 - fz);
      w *= w * w;  // sharper, so a patch keeps its character instead of averaging into its neighbours
      if (w <= 1e-9) continue;
      const TopoDrop d = drop(i, j);
      if (d.patch < 0) {
        wsum += w;
        continue;
      }
      sum += w * topoDropHeight(lib, d, mx - double(i) * spacing, mz - double(j) * spacing, spacing);
      wsum += w;
    }
  return wsum > 0 ? sum / wsum : 0;
}

}  // namespace pb::world
