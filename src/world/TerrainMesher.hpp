// Turns a chunk of terrain into one triangle list, ready to upload, with each material's colour on its vertices (the
// renderer draws faces that face up with a stud texture and the rest with a plate-side texture, in one draw call).
// UVs count studs across and plates up. Flat tops are merged into rectangles, and side walls into strips, so a
// chunk costs triangles only where the ground steps.
//
// Runs on worker threads: it reads only generated columns (thread-safe) and a snapshot of the player's edits taken on
// the main thread. Level of detail `lod` 0 is full detail; lod 1 and 2 merge 2 x 2 and 4 x 4 columns into one, for
// distant chunks (edits are ignored there).
#pragma once

#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "world/Terrain.hpp"

namespace pb::world {

struct MeshArrays {
  std::vector<float> pos, nrm, uv;  // unindexed triangles
  std::vector<std::uint8_t> col;    // RGBA per vertex
  bool empty() const { return pos.empty(); }
  std::size_t triangles() const { return pos.size() / 9; }
};

// The range of a chunk's yearly mean temperatures and seasonal swings, so the renderer can tell whether another day's
// snow could look different there.
struct ChunkClimate {
  float tMin = 0, tMax = 0, swingMin = 0, swingMax = 0;
  bool water = false, sea = false;                 // has open water; some of it is the sea's
  bool snowPossible(double yearFraction) const;    // could snow lie anywhere in it that day?
  bool snowEverywhere(double yearFraction) const;  // does it lie on every dry column that day?
  bool iceEverywhere(double yearFraction) const;   // is all its open water frozen that day (or is there none)?
  // Would the chunk look the same with the snow and ice of day a as of day b (fractions of the year; -1 for none)?
  bool sameSnow(double a, double b) const;
};

struct ChunkMesh {
  std::int64_t cx = 0, cz = 0;
  int lod = 0;
  std::uint32_t version = 0;
  // Positions are metres from the chunk's corner (cx * kChunkCells, 0, cz * kChunkCells cells), so they stay precise
  // in floats however far out the chunk is; draw it moved there. Texture coordinates are in cells, from the corner too.
  MeshArrays mesh;
  float minY = 0, maxY = 0;           // metres, for culling
  double snowYear = -1;                // the fraction of the year its snow is for (-1: none)
  ChunkClimate climate;
  std::size_t triangles() const;
};

// The edits in a chunk and the ring of chunks around it, by column.
struct EditSnapshot {
  std::unordered_map<std::uint64_t, std::vector<std::pair<std::int32_t, Mat>>> columns;  // column key -> (y, mat)
  static std::uint64_t key(std::int64_t x, std::int64_t z) { return chunkKey(x, z); }
};
EditSnapshot snapshotEdits(const Terrain& t, std::int64_t cx, std::int64_t cz);

// snowYear: the fraction of the year to lay snow and ice for (world/Climate.hpp); -1 for none.
void meshChunk(const Terrain& t, std::int64_t cx, std::int64_t cz, int lod, const EditSnapshot& edits, ChunkMesh& out,
               double snowYear = -1);

}  // namespace pb::world
