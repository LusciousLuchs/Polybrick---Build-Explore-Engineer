#include "world/Terrain.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "world/Climate.hpp"

namespace pb::world {

namespace {
constexpr std::int64_t kStud = kTicksPerStud, kPlate = kTicksPerPlate;
}

std::uint64_t chunkKey(std::int64_t cx, std::int64_t cz) {
  return (std::uint64_t(std::uint32_t(cx)) << 32) | std::uint32_t(cz);
}

// 24 bits each for x and z (the low bits; the chunk gives the rest), 16 for y (+-32768 plates, 3.9 km).
std::uint64_t cellKey(std::int64_t x, std::int64_t y, std::int64_t z) {
  return ((std::uint64_t(x) & 0xFFFFFF) << 40) | ((std::uint64_t(y) & 0xFFFF) << 24) | (std::uint64_t(z) & 0xFFFFFF);
}

CellPos cellFromKey(std::uint64_t chunk, std::uint64_t k) {
  const std::uint64_t sign = 1ull << 15;
  const std::int64_t y = std::int64_t((((k >> 24) & 0xFFFF) ^ sign) - sign);
  // The cell is one of the chunk's 32 columns along each axis: its low 24 bits pick which.
  auto unwrap = [](std::uint64_t low, std::int64_t chunkCoord) {
    const std::int64_t base = chunkCoord * kChunkCells;
    return base + std::int64_t((low - std::uint64_t(base)) & 0xFFFFFF);
  };
  const std::int64_t cx = std::int32_t(std::uint32_t(chunk >> 32)), cz = std::int32_t(std::uint32_t(chunk));
  return {unwrap((k >> 40) & 0xFFFFFF, cx), y, unwrap(k & 0xFFFFFF, cz)};
}

std::shared_ptr<const ChunkColumns> Terrain::chunk(std::int64_t cx, std::int64_t cz) const {
  const std::uint64_t key = chunkKey(cx, cz);
  {
    std::shared_lock<std::shared_mutex> l(cacheMu_);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;
  }
  auto c = std::make_shared<ChunkColumns>();
  c->cx = cx;
  c->cz = cz;
  for (int lz = 0; lz < kChunkCells; ++lz)
    for (int lx = 0; lx < kChunkCells; ++lx)
      c->cols[lz * kChunkCells + lx] = gen_.column(cx * kChunkCells + lx, cz * kChunkCells + lz);
  std::unique_lock<std::shared_mutex> l(cacheMu_);
  auto [it, inserted] = cache_.emplace(key, std::move(c));
  return it->second;
}

std::shared_ptr<const ChunkColumns> Terrain::cachedChunk(std::int64_t cx, std::int64_t cz) const {
  std::shared_lock<std::shared_mutex> l(cacheMu_);
  auto it = cache_.find(chunkKey(cx, cz));
  return it != cache_.end() ? it->second : nullptr;
}

Column Terrain::column(std::int64_t x, std::int64_t z) const {
  const std::int64_t cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
  if (const std::shared_ptr<const ChunkColumns> c = cachedChunk(cx, cz))
    return c->at(int(x - cx * kChunkCells), int(z - cz * kChunkCells));
  // A chunk that hasn't been made: just this column, from the generator. Making all 1024 of them would take a few
  // milliseconds, and a look at one spot far out (an animal's, a tree's) mustn't stall the frame; the terrain
  // renderer's workers make the chunks about the camera.
  return gen_.column(x, z);
}

Mat Terrain::cell(std::int64_t x, std::int64_t y, std::int64_t z) const {
  if (!edits_.empty()) {
    auto ce = edits_.find(chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells)));
    if (ce != edits_.end()) {
      auto it = ce->second.find(cellKey(x, y, z));
      if (it != ce->second.end()) return it->second;
    }
  }
  return baseCell(column(x, z), y);
}

bool Terrain::editAt(std::int64_t x, std::int64_t y, std::int64_t z, Mat& out) const {
  if (edits_.empty()) return false;
  auto ce = edits_.find(chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells)));
  if (ce == edits_.end()) return false;
  auto it = ce->second.find(cellKey(x, y, z));
  if (it == ce->second.end()) return false;
  out = it->second;
  return true;
}

Mat Terrain::baseCell(const Column& c, std::int64_t y) const {
  const Mat m = c.materialAt(std::int32_t(y));
  if (y == kIceY && m == Mat::Air && world::frozenOver(c, iceYear_)) return Mat::Ice;
  return m;
}

std::int64_t Terrain::baseTop(const Column& c) const {
  return world::frozenOver(c, iceYear_) ? std::int64_t(kIceY) + 1 : c.height;
}

bool Terrain::frozenOver(std::int64_t x, std::int64_t z) const { return world::frozenOver(column(x, z), iceYear_); }

std::int64_t Terrain::surfaceY(std::int64_t x, std::int64_t z) const {
  std::int64_t y = baseTop(column(x, z));
  auto ce = edits_.find(chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells)));
  if (ce == edits_.end()) return y;
  // Placed cells above, then dug cells at the top.
  std::int64_t top = y;
  for (const auto& [k, m] : ce->second) {
    const CellPos c = cellFromKey(ce->first, k);
    if (c.x == x && c.z == z && m != Mat::Air && c.y + 1 > top) top = c.y + 1;
  }
  while (top > y - 4096 && !solid(x, top - 1, z)) --top;
  return top;
}

bool Terrain::water(std::int64_t x, std::int64_t y, std::int64_t z) const {
  if (y >= 0) return false;
  const Column c = column(x, z);
  // Open water over generated low ground. A hole dug on land below sea level stays dry (no flowing water yet).
  return c.height <= 0 && y >= c.height && !solid(x, y, z);
}

bool Terrain::openWater(std::int64_t x, std::int64_t y, std::int64_t z) const {
  if (!water(x, y, z)) return false;
  for (std::int64_t k = y + 1; k < 0; ++k)  // nothing solid between it and the surface
    if (solid(x, k, z)) return false;
  return true;
}

void Terrain::setIceYear(double yearFraction) {
  if (yearFraction == iceYear_) return;
  iceYear_ = yearFraction;
  // Holes in the ice are the dug-out (Air) edits at kIceY over water: the new day's ice (or open water) replaces them.
  std::vector<CellPos> holes;
  for (auto& [ck, e] : edits_)
    for (auto& [k, m] : e) {
      if (m != Mat::Air) continue;
      const CellPos c = cellFromKey(ck, k);
      if (c.y == kIceY && column(c.x, c.z).height <= kIceY) holes.push_back(c);
    }
  for (const CellPos& c : holes) {
    edits_[chunkKey(floorDiv(c.x, kChunkCells), floorDiv(c.z, kChunkCells))].erase(cellKey(c.x, c.y, c.z));
    bump(c.x, c.z);
  }
}

void Terrain::setCell(std::int64_t x, std::int64_t y, std::int64_t z, Mat m) {
  const std::int64_t cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
  ChunkEdits& e = edits_[chunkKey(cx, cz)];
  const Mat generated = baseCell(column(x, z), y);
  if (m == generated) e.erase(cellKey(x, y, z));
  else e[cellKey(x, y, z)] = m;
  bump(x, z);
}

void Terrain::bump(std::int64_t x, std::int64_t z) {
  // This chunk, and any neighbour whose faces touch this cell.
  const std::int64_t cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
  ++versions_[chunkKey(cx, cz)];
  const std::int64_t lx = x - cx * kChunkCells, lz = z - cz * kChunkCells;
  if (lx == 0) ++versions_[chunkKey(cx - 1, cz)];
  if (lx == kChunkCells - 1) ++versions_[chunkKey(cx + 1, cz)];
  if (lz == 0) ++versions_[chunkKey(cx, cz - 1)];
  if (lz == kChunkCells - 1) ++versions_[chunkKey(cx, cz + 1)];
}

ChunkEdits Terrain::chunkEdits(std::int64_t cx, std::int64_t cz) const {
  auto it = edits_.find(chunkKey(cx, cz));
  return it == edits_.end() ? ChunkEdits{} : it->second;
}

std::uint32_t Terrain::chunkVersion(std::int64_t cx, std::int64_t cz) const {
  auto it = versions_.find(chunkKey(cx, cz));
  return it == versions_.end() ? 0 : it->second;
}

void Terrain::clearEdits() {
  for (auto& [k, e] : edits_) ++versions_[k];
  edits_.clear();
  // Neighbours of edited chunks may show faces of edited cells: bump everything we know about.
  for (auto& [k, v] : versions_) ++v;
}

std::size_t Terrain::cachedChunks() const {
  std::shared_lock<std::shared_mutex> l(cacheMu_);
  return cache_.size();
}

void Terrain::trimCache(std::int64_t cx, std::int64_t cz, int keepRadius) {
  std::unique_lock<std::shared_mutex> l(cacheMu_);
  for (auto it = cache_.begin(); it != cache_.end();) {
    const auto& c = *it->second;
    if (std::llabs(c.cx - cx) > keepRadius || std::llabs(c.cz - cz) > keepRadius) it = cache_.erase(it);
    else ++it;
  }
}

// ---- Ground ----------------------------------------------------------------------------------------------------------

bool Terrain::intersects(const TickBox& b) const {
  const std::int64_t x0 = floorDiv(b.min.x, kStud), x1 = floorDiv(b.max.x - 1, kStud);
  const std::int64_t y0 = floorDiv(b.min.y, kPlate), y1 = floorDiv(b.max.y - 1, kPlate);
  const std::int64_t z0 = floorDiv(b.min.z, kStud), z1 = floorDiv(b.max.z - 1, kStud);
  for (std::int64_t x = x0; x <= x1; ++x)
    for (std::int64_t z = z0; z <= z1; ++z) {
      // Quick column test first: nothing generated that high and no edits in this chunk.
      const Column c = column(x, z);
      const bool edited = edits_.count(chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells))) != 0;
      if (!edited && y0 >= baseTop(c)) continue;
      for (std::int64_t y = y0; y <= y1; ++y)
        if (solid(x, y, z)) return true;
    }
  return false;
}

bool Terrain::studAt(IVec3 p) const {
  if (floorMod(p.x, kStud) != kStud / 2 || floorMod(p.z, kStud) != kStud / 2 || floorMod(p.y, kPlate) != 0)
    return false;
  const std::int64_t x = floorDiv(p.x, kStud), z = floorDiv(p.z, kStud), y = p.y / kPlate;
  return solid(x, y - 1, z) && !solid(x, y, z);
}

void Terrain::studsNear(const TickBox& b, const std::function<void(IVec3)>& f) const {
  const std::int64_t x0 = floorDiv(b.min.x - kStud, kStud), x1 = floorDiv(b.max.x + kStud, kStud);
  const std::int64_t z0 = floorDiv(b.min.z - kStud, kStud), z1 = floorDiv(b.max.z + kStud, kStud);
  // A stud stands on top of a cell, 2 ticks tall: only cells whose top is within the box's height matter.
  const std::int64_t y0 = floorDiv(b.min.y - 2, kPlate), y1 = floorDiv(b.max.y, kPlate);
  for (std::int64_t x = x0; x <= x1; ++x)
    for (std::int64_t z = z0; z <= z1; ++z)
      for (std::int64_t y = y0; y <= y1; ++y)
        if (solid(x, y - 1, z) && !solid(x, y, z)) f({x * kStud + kStud / 2, y * kPlate, z * kStud + kStud / 2});
}

bool Terrain::raycast(DVec3 o, DVec3 d, double maxT, double& t, Dir& face) const {
  CellPos c;
  return raycastCell(o, d, maxT, t, face, c);
}

bool Terrain::raycastCell(DVec3 o, DVec3 d, double maxT, double& tOut, Dir& face, CellPos& hitCell) const {
  // Amanatides-Woo through cells, in cell units (x and z in studs, y in plates).
  const double O[3] = {o.x / kStud, o.y / kPlate, o.z / kStud};
  const double D[3] = {d.x / kStud, d.y / kPlate, d.z / kStud};
  std::int64_t c[3] = {std::int64_t(std::floor(O[0])), std::int64_t(std::floor(O[1])), std::int64_t(std::floor(O[2]))};
  std::int64_t step[3];
  double tMax[3], tDelta[3];
  for (int k = 0; k < 3; ++k) {
    if (D[k] > 0) {
      step[k] = 1;
      tMax[k] = (double(c[k] + 1) - O[k]) / D[k];
      tDelta[k] = 1.0 / D[k];
    } else if (D[k] < 0) {
      step[k] = -1;
      tMax[k] = (O[k] - double(c[k])) / -D[k];
      tDelta[k] = -1.0 / D[k];
    } else {
      step[k] = 0;
      tMax[k] = tDelta[k] = std::numeric_limits<double>::infinity();
    }
  }
  if (solid(c[0], c[1], c[2])) return false;  // starting inside the ground
  if (!std::isfinite(maxT)) maxT = 1e7;
  for (int i = 0; i < 20000; ++i) {
    int k = tMax[0] < tMax[1] ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
    const double t = tMax[k];
    if (t > maxT) return false;
    c[k] += step[k];
    tMax[k] += tDelta[k];
    if (solid(c[0], c[1], c[2])) {
      tOut = t;
      face = k == 0 ? (step[0] > 0 ? Dir::NegX : Dir::PosX)
                    : k == 1 ? (step[1] > 0 ? Dir::NegY : Dir::PosY) : (step[2] > 0 ? Dir::NegZ : Dir::PosZ);
      hitCell = {c[0], c[1], c[2]};
      return true;
    }
  }
  return false;
}

}  // namespace pb::world
