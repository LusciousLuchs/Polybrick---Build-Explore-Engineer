// The terrain of a world: generated columns plus the player's edits (dug or placed cells). It is the Ground that parts
// stand on, so bricks snap onto the studs on top of exposed terrain cells.
//
// Coordinates: cell (x, y, z) covers ticks [10x, 10x+10) x [4y, 4y+4) x [10z, 10z+10); one stud across, one plate
// tall. Columns are generated on demand and cached per chunk; the cache is safe to read from worker threads. Edits
// belong to the main thread (the game's simulation); workers get a copy of a chunk's edits when they mesh it.
#pragma once

#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

#include "core/assembly/Ground.hpp"
#include "world/WorldGen.hpp"

namespace pb::world {

struct CellPos {
  std::int64_t x = 0, y = 0, z = 0;
  bool operator==(const CellPos&) const = default;
};

std::uint64_t chunkKey(std::int64_t cx, std::int64_t cz);
// A cell's key within its chunk's edits. It keeps 24 bits of x and z, so it only means something together with the
// chunk it's filed under: cellFromKey takes that chunk's key too, and gives back the cell anywhere in the world.
std::uint64_t cellKey(std::int64_t x, std::int64_t y, std::int64_t z);
CellPos cellFromKey(std::uint64_t chunk, std::uint64_t key);

struct ChunkColumns {
  std::int64_t cx = 0, cz = 0;
  Column cols[kChunkCells * kChunkCells];
  const Column& at(int lx, int lz) const { return cols[lz * kChunkCells + lx]; }
};

// A chunk's edits: cell key -> material (Air for dug out).
using ChunkEdits = std::unordered_map<std::uint64_t, Mat>;

class Terrain : public Ground {
 public:
  explicit Terrain(const WorldGen& gen) : gen_(gen) {}
  const WorldGen& generator() const { return gen_; }

  // ---- Reading (any thread for columns; main thread for anything that includes edits) ----
  std::shared_ptr<const ChunkColumns> chunk(std::int64_t cx, std::int64_t cz) const;
  // The chunk's columns if they've been made already; null otherwise (never generates).
  std::shared_ptr<const ChunkColumns> cachedChunk(std::int64_t cx, std::int64_t cz) const;
  // One column: from its chunk if that's been made, otherwise straight from the generator (which doesn't make the
  // chunk: use chunk() for that).
  Column column(std::int64_t x, std::int64_t z) const;
  Mat cell(std::int64_t x, std::int64_t y, std::int64_t z) const;
  bool solid(std::int64_t x, std::int64_t y, std::int64_t z) const { return cell(x, y, z) != Mat::Air; }
  // The y just above the highest solid cell of the column (where you stand), including edits.
  std::int64_t surfaceY(std::int64_t x, std::int64_t z) const;
  // Water: open cells at or below sea level that aren't dug-out land.
  bool water(std::int64_t x, std::int64_t y, std::int64_t z) const;
  // Water you can reach from above: nothing solid (such as ice) between it and sea level.
  bool openWater(std::int64_t x, std::int64_t y, std::int64_t z) const;

  // ---- Ice (main thread) ----
  // The day whose ice lies on open water (a fraction of the year, world/Climate.hpp; -1 for none). A new day closes
  // the holes cut in the ice: they freeze over again, or thaw away with the rest of it.
  void setIceYear(double yearFraction);
  double iceYear() const { return iceYear_; }
  // Is the water of this column frozen over today (at y = kIceY), whether or not a hole was cut in it?
  bool frozenOver(std::int64_t x, std::int64_t z) const;

  // ---- Editing (main thread) ----
  void setCell(std::int64_t x, std::int64_t y, std::int64_t z, Mat m);
  // The edit at a cell, if there is one (never generates anything).
  bool editAt(std::int64_t x, std::int64_t y, std::int64_t z, Mat& out) const;
  // Every edit, for saving; and a chunk's edits, for meshing.
  const std::unordered_map<std::uint64_t, ChunkEdits>& edits() const { return edits_; }
  ChunkEdits chunkEdits(std::int64_t cx, std::int64_t cz) const;
  // Bumped whenever a chunk's cells change (including at its edge, which changes its neighbour's faces).
  std::uint32_t chunkVersion(std::int64_t cx, std::int64_t cz) const;
  void clearEdits();

  // ---- Ground (ticks) ----
  bool intersects(const TickBox& box) const override;
  bool studAt(IVec3 pos) const override;
  void studsNear(const TickBox& box, const std::function<void(IVec3)>& f) const override;
  bool raycast(DVec3 origin, DVec3 dir, double maxT, double& t, Dir& face) const override;
  // The same ray, also giving the cell that was hit.
  bool raycastCell(DVec3 origin, DVec3 dir, double maxT, double& t, Dir& face, CellPos& cell) const;

  // Drops cached columns of chunks farther than `keepRadius` chunks from (cx, cz).
  void trimCache(std::int64_t cx, std::int64_t cz, int keepRadius);
  std::size_t cachedChunks() const;  // chunks of generated columns held in memory

 private:
  Mat baseCell(const Column& c, std::int64_t y) const;  // generated, with today's ice
  std::int64_t baseTop(const Column& c) const;
  void bump(std::int64_t x, std::int64_t z);

  const WorldGen& gen_;
  double iceYear_ = -1;
  mutable std::shared_mutex cacheMu_;
  mutable std::unordered_map<std::uint64_t, std::shared_ptr<const ChunkColumns>> cache_;
  std::unordered_map<std::uint64_t, ChunkEdits> edits_;  // chunk key -> its edits
  std::unordered_map<std::uint64_t, std::uint32_t> versions_;
};

}  // namespace pb::world
