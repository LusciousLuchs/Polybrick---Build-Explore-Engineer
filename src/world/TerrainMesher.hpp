// Turns a chunk of terrain into triangle lists, ready to upload: one list of top faces and one of side faces per
// terrain material (the renderer draws tops with a stud texture and sides with a plate texture, tinted by material).
//
// Runs on worker threads: it reads only generated columns (thread-safe) and a snapshot of the player's edits taken on
// the main thread. Level of detail `lod` 0 is full detail; lod 1 and 2 merge 2 x 2 and 4 x 4 columns into one, for
// distant chunks (edits are ignored there). Flat tops are merged into rectangles.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "world/Terrain.hpp"

namespace pb::world {

struct MeshArrays {
  std::vector<float> pos, nrm, uv;  // unindexed triangles
  bool empty() const { return pos.empty(); }
  std::size_t triangles() const { return pos.size() / 9; }
};

struct ChunkMesh {
  std::int64_t cx = 0, cz = 0;
  int lod = 0;
  std::uint32_t version = 0;
  std::vector<MeshArrays> top, side;  // indexed by Mat
  float minY = 0, maxY = 0;           // metres, for culling
  std::size_t triangles() const;
};

// The edits in a chunk and the ring of chunks around it, by column.
struct EditSnapshot {
  std::unordered_map<std::uint64_t, std::vector<std::pair<std::int32_t, Mat>>> columns;  // column key -> (y, mat)
  static std::uint64_t key(std::int64_t x, std::int64_t z) { return chunkKey(x, z); }
};
EditSnapshot snapshotEdits(const Terrain& t, std::int64_t cx, std::int64_t cz);

void meshChunk(const Terrain& t, std::int64_t cx, std::int64_t cz, int lod, const EditSnapshot& edits, ChunkMesh& out);

}  // namespace pb::world
