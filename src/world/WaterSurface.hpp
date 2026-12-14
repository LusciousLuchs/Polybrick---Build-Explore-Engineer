// The water surface around the camera, as data for the renderer: what the water is like on a 1.2 m grid (depth,
// swell strength, river current), kept per chunk, and the rings of mesh that carry it.
//
// The mesh is a set of square rings around an anchor that moves in 19.2 m steps: the middle square has a vertex every
// 1.2 m out to 57.6 m, and each ring round it has half as many, twice as far apart, out to twice the distance. A
// vertex stays put in the world until the anchor moves, so the water under you never shimmers as you walk. Each vertex
// carries four bytes: the swell's strength (0 at the shore, under ice and mostly on rivers), the depth (to 8 m), and
// the current (x and z, -2..2 m/s); and how close it is to dry land, for foam. Land and ice get depth 0, which the
// shader draws as no water at all.
//
// Everything here reads the terrain on the main thread; nothing is uploaded to the GPU (render/WaterRenderer does).
#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "world/Terrain.hpp"

namespace pb::world {

class WaterSurface {
 public:
  static constexpr int kStepCells = 4;                    // cells between vertices of the middle square
  static constexpr double kStepM = kStepCells * kCellM;   // 1.2 m
  static constexpr int kHalfSteps = 48;                   // the middle square reaches 48 steps (57.6 m) out
  static constexpr int kLevels = 5;                       // the middle square and four rings: out to 921.6 m
  static constexpr int kAnchorSteps = 16;                 // the anchor moves in 16 steps (19.2 m), the coarsest spacing
  static constexpr int kTileSide = kChunkCells / kStepCells;  // 8 x 8 samples a chunk
  static constexpr float kDepthFull = 8.0f;               // the depth byte's full scale (metres)

  using Sample = std::array<std::uint8_t, 4>;  // swell, depth, current x, current z

  explicit WaterSurface(const Terrain& terrain) : terrain_(terrain) {}

  // Brings the samples of the chunks within `reach` metres of (x, z) up to date, nearest first, working out at most
  // `maxTiles` chunks. Chunks the terrain hasn't made yet are skipped (their water reads as open sea); edits and a
  // new day's ice redo the chunks they change. Returns the number of chunks worked out.
  int update(double x, double z, double reach, int maxTiles);
  // Has any sample changed since the last call, within this many metres of the anchor (square)? Clears the flags.
  bool takeChanged(int level);

  // The anchor for a camera at (x, z): in steps, a multiple of kAnchorSteps.
  static void anchorFor(double x, double z, std::int64_t& ai, std::int64_t& aj);
  // How far a level reaches from the anchor, in steps.
  static std::int64_t levelHalfSteps(int level) { return std::int64_t(kHalfSteps) << level; }
  // How many levels it takes to cover `distance` metres around a camera anywhere within the anchor's step.
  static int levelsFor(double distance);

  // The sample at step (i, j) (world cell 4i, 4j).
  Sample sample(std::int64_t i, std::int64_t j) const;
  // Level `level`'s triangles around the anchor: positions (x, 0, z) in metres relative to the anchor, a colour per
  // vertex (the sample), and texture coordinates whose u is 1 where the water meets dry land and 0 away from it.
  // Triangles face up (counter-clockwise seen from above).
  void build(int level, std::int64_t ai, std::int64_t aj, std::vector<float>& pos, std::vector<std::uint8_t>& rgba,
             std::vector<float>& shore) const;

  std::size_t tiles() const { return tiles_.size(); }

 private:
  struct Tile {
    std::array<Sample, kTileSide * kTileSide> s{};
    std::uint32_t version = 0;
    double iceYear = -2;
  };
  void fill(std::int64_t cx, std::int64_t cz, const ChunkColumns& cols, Tile& t) const;
  void markChanged(std::int64_t cx, std::int64_t cz);

  const Terrain& terrain_;
  std::unordered_map<std::uint64_t, Tile> tiles_;
  std::int64_t lastAi_ = 0, lastAj_ = 0;
  std::array<bool, kLevels> changed_{};
  mutable const Tile* lastTile_ = nullptr;
  mutable std::uint64_t lastKey_ = ~0ull;
};

}  // namespace pb::world
