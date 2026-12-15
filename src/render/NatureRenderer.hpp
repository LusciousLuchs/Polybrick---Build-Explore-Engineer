// Draws natural features (trees, bushes, rocks, ores) and survival workstations from their Blender-made OBJ files
// (art/nature): one mesh per colour group, in three levels of detail:
//   near    studs on every open top (art/nature/models), drawn one feature at a time;
//   middle  no studs, flat faces merged (models_far);
//   far     coarsened to big blocks (models_lod2).
// Middle and far features are merged per chunk into one mesh with a colour per vertex, so a chunk of forest is one
// draw call; chunks the camera can't see aren't drawn at all.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "render/BrickRenderer.hpp"
#include "survival/SurvivalWorld.hpp"
#include "world/WorldGen.hpp"

namespace pb {

class NatureRenderer {
 public:
  bool init(const world::FeatureLibrary& features, const survival::Rules& rules, const std::string& gameRoot,
            std::string& errors);
  void shutdown();

  struct Ranges {
    float near = 24;      // metres: studded models, one by one
    float middle = 64;    // metres: merged stud-less models; beyond: merged blocks
    float far = 200;      // metres: nothing beyond
    float small = 45;     // metres: features under a metre tall (grass, stones) aren't drawn beyond this
  };
  // The features of one chunk (key = world::chunkKey). Call each frame for every chunk in range; `list` must be the
  // same contents as long as the chunk is unchanged (it's compared to decide when to rebuild). `cam` is where the
  // renderer draws the camera (relative to its origin).
  void drawChunk(BrickRenderer& r, std::uint64_t key, const std::vector<world::Feature>& list,
                 foundry::compat::Vector3 cam, const Ranges& ranges);
  // Call once a frame after the chunks: lets go of merged meshes for chunks that weren't drawn for a while.
  void endFrame();

  // A station; `alpha` < 1 and a tint for placement ghosts.
  void drawStation(BrickRenderer& r, survival::StationIndex def, foundry::compat::Vector3 baseCentre, int rot, bool lit,
                   float alpha = 1, float tint = 0, foundry::compat::Color tintColor = {255, 255, 255, 255});
  // The same through a frame: `t` puts the station's base centre (turned by its rotation already) where it's drawn.
  // For workstations aboard a vessel.
  void drawStationAt(BrickRenderer& r, survival::StationIndex def, foundry::compat::Matrix t, bool lit, float alpha = 1,
                     float tint = 0, foundry::compat::Color tintColor = {255, 255, 255, 255});

  std::size_t batches() const { return batches_.size(); }

 private:
  struct Model {
    int mesh = -1;
    foundry::compat::Color color{255, 255, 255, 255};
    bool leaves = false;                       // changes colour (or falls) with the seasons
    std::uint8_t seasons = world::kAllSeasons;  // only there in these (berries)
  };
  // A model's colour on a feature today; false if it isn't there (fallen leaves, berries out of season).
  bool look(const world::FeatureDef& d, const Model& m, const world::Feature& f, foundry::compat::Color& c) const;
  // One colour group's mesh at each level of detail (0 near, 1 middle, 2 far), on the GPU, and the middle and far
  // versions also on the CPU, for merging. shade: a grey per vertex that multiplies the group's colour (foliage is
  // dark inside and light at the tips); empty when the file has none.
  struct Lods {
    foundry::compat::Mesh gpu[3]{};
    bool has[3] = {false, false, false};
    std::vector<float> pos[3], nrm[3];
    std::vector<std::uint8_t> shade[3];
  };
  struct Batch {
    int lod = -1;
    std::uint64_t signature = 0;
    foundry::compat::Mesh mesh{};
    bool has = false;
    foundry::compat::Vector3 lo{}, hi{};  // metres from the chunk's corner
    std::uint64_t lastFrame = 0;
  };
  int meshFor(const std::string& rel, const std::string& root, std::string& errors);
  void drawModels(BrickRenderer& r, const std::vector<Model>& ms, foundry::compat::Matrix t, int lod, float alpha,
                  float tint, foundry::compat::Color tintColor, const world::Feature* f = nullptr);
  // Merges a chunk's features into one mesh, relative to the chunk's corner.
  void build(Batch& b, const std::vector<world::Feature>& list, DVec3 corner, int lod, float chunkDistance,
             const Ranges& ranges);
  static void freeBatch(Batch& b);

  const world::FeatureLibrary* defs_ = nullptr;
  std::vector<Lods> meshes_;
  std::unordered_map<std::string, int> byPath_;
  std::vector<std::vector<Model>> features_, stations_, stationsLit_;
  std::unordered_map<std::uint64_t, Batch> batches_;
  std::uint64_t frame_ = 0;
  double buildMs_ = 0;  // time spent merging this frame
  bool ready_ = false;
};

}  // namespace pb
