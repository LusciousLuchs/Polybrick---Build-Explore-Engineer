// Draws animals from their Blender-made rigs (art/creatures): one mesh per part and colour group, posed each frame from
// what the animal is doing. Legs swing about their hips with the walk cycle, heads drop to graze, a bear rears up, an
// elephant raises its trunk, a scorpion's sting arcs over, the dead lie on their side. Far away, one stud-less mesh
// per colour group stands in for the whole animal. Also draws the small pieces hit effects are made of.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "life/Ecosystem.hpp"
#include "render/BrickRenderer.hpp"

namespace pb {

class CreatureRenderer {
 public:
  bool init(const life::SpeciesLibrary& species, const std::string& gameRoot, std::string& errors);
  void shutdown();
  bool ready() const { return ready_; }

  // `time` (seconds, any origin) drives idle motion; `tint` mixes in `tintColor` (hurt, aimed at).
  void draw(BrickRenderer& r, const life::Ecosystem& eco, const life::Creature& c, float distance, float time,
            float tint = 0, foundry::compat::Color tintColor = {255, 255, 255, 255});

  enum class Fx { RoundPlate, Chip, Splat };
  void drawFx(BrickRenderer& r, Fx kind, foundry::compat::Matrix t, foundry::compat::Color c);

 private:
  enum class Role { Body, Neck, Head, Leg, Tail, Trunk, Ear, Claw, Stinger, Decor };
  struct Piece {
    int mesh = -1;
    foundry::compat::Color color{255, 255, 255, 255};
  };
  struct Part {
    std::string name;
    Role role = Role::Decor;
    int parent = -1;
    foundry::compat::Vector3 pivot{};
    std::vector<Piece> pieces;
    float phase = 0;
    int side = 0;
    bool front = false, leaderOnly = false, swingY = false;
    bool hasRear = false;
    foundry::compat::Vector3 rear{};
  };
  struct Rig {
    bool ok = false;
    std::vector<Part> parts;      // parents before children
    std::vector<Piece> far;
    std::string gait = "walk";
    float bodyWidth = 0.4f, height = 1, legLength = 0.5f;
  };
  int meshFor(const std::string& rel, const std::string& root, std::string& errors);
  bool loadRig(const std::string& rel, const std::string& root, Rig& out, std::string& errors);

  std::vector<foundry::compat::Mesh> meshes_;
  std::unordered_map<std::string, int> byPath_;
  std::vector<Rig> rigs_;          // by species
  int fx_[3] = {-1, -1, -1};
  bool ready_ = false;
};

}  // namespace pb
