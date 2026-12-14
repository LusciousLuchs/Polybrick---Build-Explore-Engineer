#include "world/WaterSurface.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "world/Climate.hpp"
#include "world/Waves.hpp"

namespace pb::world {

namespace {

constexpr WaterSurface::Sample kOpenSea{255, 255, 128, 128};  // not worked out yet: open, deep sea
constexpr WaterSurface::Sample kDry{0, 0, 128, 128};

std::uint8_t toByte(float v) { return std::uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); }
std::uint8_t currentByte(float v) { return toByte(v / 4.0f + 0.5f); }

}  // namespace

void WaterSurface::anchorFor(double x, double z, std::int64_t& ai, std::int64_t& aj) {
  const double span = kStepM * kAnchorSteps;
  ai = std::int64_t(std::floor(x / span + 0.5)) * kAnchorSteps;
  aj = std::int64_t(std::floor(z / span + 0.5)) * kAnchorSteps;
}

int WaterSurface::levelsFor(double distance) {
  // The camera can be half an anchor step off the anchor along either axis.
  const double off = kStepM * kAnchorSteps * 0.5;
  for (int l = 0; l < kLevels; ++l)
    if (double(levelHalfSteps(l)) * kStepM - off >= distance) return l + 1;
  return kLevels;
}

void WaterSurface::fill(std::int64_t cx, std::int64_t cz, const ChunkColumns& cols, Tile& t) const {
  // Rivers (version 5 worlds): one look at the river in each quarter of the chunk.
  bool inland[2][2] = {};
  float fx[2][2] = {}, fz[2][2] = {};
  for (int qj = 0; qj < 2; ++qj)
    for (int qi = 0; qi < 2; ++qi) {
      const double x = (double(cx * kChunkCells) + 8 + 16 * qi) * kCellM, z = (double(cz * kChunkCells) + 8 + 16 * qj) * kCellM;
      const WorldGen::River r = terrain_.generator().river(x, z);
      inland[qj][qi] = r.bank < 0;
      riverCurrent(r.width, r.bank, r.delta, r.flowX, r.flowZ, fx[qj][qi], fz[qj][qi]);
    }
  for (int sj = 0; sj < kTileSide; ++sj)
    for (int si = 0; si < kTileSide; ++si) {
      Sample& out = t.s[std::size_t(sj * kTileSide + si)];
      const int lx = si * kStepCells, lz = sj * kStepCells;
      const std::int64_t X = cx * kChunkCells + lx, Z = cz * kChunkCells + lz;
      const Column& col = cols.at(lx, lz);
      if (col.height > 0 || !terrain_.water(X, -1, Z) ||
          (terrain_.frozenOver(X, Z) && terrain_.cell(X, kIceY, Z) == Mat::Ice)) {
        out = kDry;
        continue;
      }
      const float depth = float(-double(col.height) * kPlateM);
      const int qi = si * 2 / kTileSide, qj = sj * 2 / kTileSide;
      out = {toByte(Waves::waveScale(depth, inland[qj][qi])), toByte(std::max(depth, 0.12f) / kDepthFull),
             currentByte(fx[qj][qi]), currentByte(fz[qj][qi])};
    }
}

void WaterSurface::markChanged(std::int64_t cx, std::int64_t cz) {
  // The chunk's middle, in steps from the anchor, and its half-size in steps.
  const std::int64_t half = kTileSide / 2;
  const std::int64_t di = cx * kTileSide + half - lastAi_, dj = cz * kTileSide + half - lastAj_;
  const std::int64_t d = std::max(std::llabs(di), std::llabs(dj));
  for (int l = 0; l < kLevels; ++l) {
    const std::int64_t outer = levelHalfSteps(l), inner = l == 0 ? -1 : levelHalfSteps(l - 1);
    if (d - half <= outer && d + half >= inner) changed_[std::size_t(l)] = true;
  }
}

bool WaterSurface::takeChanged(int level) {
  const bool c = changed_[std::size_t(level)];
  changed_[std::size_t(level)] = false;
  return c;
}

int WaterSurface::update(double x, double z, double reach, int maxTiles) {
  anchorFor(x, z, lastAi_, lastAj_);
  const std::int64_t ccx = floorDiv(std::int64_t(std::floor(x / kCellM)), kChunkCells),
                     ccz = floorDiv(std::int64_t(std::floor(z / kCellM)), kChunkCells);
  const std::int64_t R = std::int64_t(std::ceil(reach / (kChunkCells * kCellM))) + 1;
  // Forget chunks well out of reach.
  for (auto it = tiles_.begin(); it != tiles_.end();) {
    const std::int64_t cx = std::int32_t(std::uint32_t(it->first >> 32)), cz = std::int32_t(std::uint32_t(it->first));
    if (std::llabs(cx - ccx) > R + 2 || std::llabs(cz - ccz) > R + 2) {
      it = tiles_.erase(it);
      lastTile_ = nullptr;
      lastKey_ = ~0ull;
    } else {
      ++it;
    }
  }
  const double ice = terrain_.iceYear();
  int done = 0;
  for (std::int64_t r = 0; r <= R; ++r)
    for (std::int64_t dz = -r; dz <= r; ++dz)
      for (std::int64_t dx = -r; dx <= r; ++dx) {
        if (std::max(std::llabs(dx), std::llabs(dz)) != r) continue;
        const std::int64_t cx = ccx + dx, cz = ccz + dz;
        const std::uint64_t key = chunkKey(cx, cz);
        const std::uint32_t version = terrain_.chunkVersion(cx, cz);
        auto it = tiles_.find(key);
        if (it != tiles_.end() && it->second.version == version && it->second.iceYear == ice) continue;
        if (done >= maxTiles) return done;
        const std::shared_ptr<const ChunkColumns> cols = terrain_.cachedChunk(cx, cz);
        if (!cols) continue;
        Tile& t = tiles_[key];
        fill(cx, cz, *cols, t);
        t.version = version;
        t.iceYear = ice;
        markChanged(cx, cz);
        ++done;
      }
  return done;
}

WaterSurface::Sample WaterSurface::sample(std::int64_t i, std::int64_t j) const {
  const std::int64_t cx = floorDiv(i, kTileSide), cz = floorDiv(j, kTileSide);
  const std::uint64_t key = chunkKey(cx, cz);
  if (key != lastKey_) {
    auto it = tiles_.find(key);
    lastTile_ = it != tiles_.end() ? &it->second : nullptr;
    lastKey_ = key;
  }
  if (!lastTile_) return kOpenSea;
  return lastTile_->s[std::size_t((j - cz * kTileSide) * kTileSide + (i - cx * kTileSide))];
}

void WaterSurface::build(int level, std::int64_t ai, std::int64_t aj, std::vector<float>& pos, std::vector<std::uint8_t>& rgba,
                         std::vector<float>& shore) const {
  pos.clear();
  rgba.clear();
  shore.clear();
  const std::int64_t step = std::int64_t(1) << level, H = levelHalfSteps(level),
                     inner = level == 0 ? 0 : levelHalfSteps(level - 1);
  // Every vertex's sample, with a border of one more all round for the shore test.
  const std::int64_t n = 2 * H / step + 1, w = n + 2;
  std::vector<Sample> g(static_cast<std::size_t>(w * w));
  for (std::int64_t m = 0; m < w; ++m)
    for (std::int64_t k = 0; k < w; ++k)
      g[std::size_t(m * w + k)] = sample(ai - H + (k - 1) * step, aj - H + (m - 1) * step);
  auto at = [&](std::int64_t k, std::int64_t m) -> const Sample& { return g[std::size_t((m + 1) * w + (k + 1))]; };
  // Shore: water next to dry land (any of its eight neighbours), where the foam gathers.
  auto shoreAt = [&](std::int64_t k, std::int64_t m) {
    if (at(k, m)[1] == 0) return 1.0f;
    int dry = 0;
    for (int dm = -1; dm <= 1; ++dm)
      for (int dk = -1; dk <= 1; ++dk)
        if ((dk || dm) && at(k + dk, m + dm)[1] == 0) ++dry;
    return std::min(1.0f, float(dry) * 0.5f);
  };
  const float s = float(kStepM);
  for (std::int64_t m = 0; m + 1 < n; ++m)
    for (std::int64_t k = 0; k + 1 < n; ++k) {
      const std::int64_t qi = -H + k * step, qj = -H + m * step;
      if (level > 0 && qi >= -inner && qi + step <= inner && qj >= -inner && qj + step <= inner) continue;
      const Sample &a = at(k, m), &d = at(k + 1, m), &b = at(k, m + 1), &c = at(k + 1, m + 1);
      if (a[1] == 0 && b[1] == 0 && c[1] == 0 && d[1] == 0) continue;  // all dry
      const float x0 = float(qi) * s, x1 = float(qi + step) * s, z0 = float(qj) * s, z1 = float(qj + step) * s;
      const float sa = shoreAt(k, m), sb = shoreAt(k, m + 1), sc = shoreAt(k + 1, m + 1), sd = shoreAt(k + 1, m);
      auto put = [&](float x, float z, const Sample& v, float sh) {
        pos.insert(pos.end(), {x, 0.0f, z});
        rgba.insert(rgba.end(), v.begin(), v.end());
        shore.insert(shore.end(), {sh, 0.0f});
      };
      put(x0, z0, a, sa); put(x0, z1, b, sb); put(x1, z1, c, sc);
      put(x0, z0, a, sa); put(x1, z1, c, sc); put(x1, z0, d, sd);
    }
}

}  // namespace pb::world
