// Draws survival terrain: chunk meshes built on worker threads (world::meshChunk), uploaded a few per frame, drawn
// nearest first with three levels of detail. Water is drawn by WaterRenderer.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "render/BrickRenderer.hpp"
#include "world/TerrainMesher.hpp"

namespace pb {

class TerrainRenderer {
 public:
  TerrainRenderer() = default;
  ~TerrainRenderer();
  TerrainRenderer(const TerrainRenderer&) = delete;
  TerrainRenderer& operator=(const TerrainRenderer&) = delete;

  void init(const world::Terrain& terrain);
  void shutdown();

  // Schedules missing and changed chunks around the camera (world metres) and uploads finished ones. Call once a frame.
  // Also has the workers make the ground's columns (no mesh) out to `columnsDistance`, for what reads the terrain far
  // out (water, animals, the game's rules): far chunks are meshed straight from the generator, which leaves no columns
  // behind, and making them on the main thread when something asks would stall the frame.
  void update(DVec3 cam, float distance, float columnsDistance = 0);
  // Chunks are drawn moved from their corners to where the renderer's origin (BrickRenderer::setOrigin) puts them.
  void draw(BrickRenderer& r, DVec3 cam, foundry::compat::Vector3 forward, float distance);
  // The day whose snow to show (a fraction of the year, world/Climate.hpp; -1 for none). When it changes, chunks the
  // snow could look different on are re-built in the background, nearest first.
  void setSnowYear(double yearFraction) { snowYear_ = yearFraction; }

  // Are the chunks around a point built (at any detail)? Used to hold the loading screen.
  bool readyAround(DVec3 p, int radiusChunks) const;
  std::size_t chunkCount() const { return chunks_.size(); }
  std::size_t pending() const;
  std::size_t lastTriangles() const { return lastTriangles_; }
  std::size_t lastDrawn() const { return lastDrawn_; }

 private:
  struct GpuChunk {
    int lod = -1;
    std::uint32_t version = 0;
    float minY = 0, maxY = 0;
    foundry::compat::Mesh mesh{};  // every material, one draw
    bool has = false;
    double snowYear = -1;
    world::ChunkClimate climate;
  };
  struct Job {
    std::int64_t cx, cz;
    int lod;  // -1: only make the columns
    std::uint32_t version;
    float priority;
    world::EditSnapshot edits;
    double snowYear = -1;
  };

  void worker();
  void upload(world::ChunkMesh& m);
  static void freeChunk(GpuChunk& c);
  int lodFor(float dist) const;

  const world::Terrain* terrain_ = nullptr;
  foundry::compat::Texture2D tiles_{};  // stud | plate side
  std::unordered_map<std::uint64_t, GpuChunk> chunks_;
  std::unordered_map<std::uint64_t, std::tuple<int, std::uint32_t, double>> scheduled_;  // what's queued or being built
  std::unordered_set<std::uint64_t> fetching_;  // chunks whose columns are queued or being made
  int fetchClock_ = 0;
  std::int64_t fetchCx_ = 0, fetchCz_ = 0;
  double snowYear_ = -1;

  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::vector<Job> jobs_;
  std::deque<world::ChunkMesh> done_;
  std::vector<std::uint64_t> fetched_;  // chunks whose columns were made since the last update
  std::vector<std::thread> threads_;
  std::atomic<bool> stop_{false};
  std::atomic<int> busy_{0};
  std::size_t lastTriangles_ = 0, lastDrawn_ = 0;
  bool ready_ = false;
};

}  // namespace pb
