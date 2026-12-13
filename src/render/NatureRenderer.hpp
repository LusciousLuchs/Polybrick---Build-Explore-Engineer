// Draws natural features (trees, bushes, rocks, ores) and survival workstations from their Blender-made OBJ files
// (art/nature): one mesh per colour group, a detailed version near the camera and a stud-less one further away.
#pragma once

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

  void drawFeature(BrickRenderer& r, const world::Feature& f, float distance, float detailDistance);
  // A station; `alpha` < 1 and a tint for placement ghosts.
  void drawStation(BrickRenderer& r, survival::StationIndex def, foundry::compat::Vector3 baseCentre, int rot, bool lit,
                   float alpha = 1, float tint = 0, foundry::compat::Color tintColor = {255, 255, 255, 255});

 private:
  struct Model {
    int mesh = -1;
    foundry::compat::Color color{255, 255, 255, 255};
  };
  struct MeshPair {
    foundry::compat::Mesh near{}, far{};
    bool hasNear = false, hasFar = false;
  };
  int meshFor(const std::string& rel, const std::string& root, std::string& errors);
  void drawModels(BrickRenderer& r, const std::vector<Model>& ms, foundry::compat::Matrix t, bool near, float alpha,
                  float tint, foundry::compat::Color tintColor);

  std::vector<MeshPair> meshes_;
  std::unordered_map<std::string, int> byPath_;
  std::vector<std::vector<Model>> features_, stations_, stationsLit_;
  bool ready_ = false;
};

}  // namespace pb
