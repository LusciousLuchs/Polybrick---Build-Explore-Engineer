// Draws animals from their Blender-made rigs (art/creatures): one mesh per part and colour group, posed each frame from
// what the animal is doing. Legs swing about their hips and bend at the knee with the walk cycle (a trot at a walk, a
// gallop when it runs, small steps as it turns on the spot), heads drop to graze, a bear rears up, an elephant raises
// its trunk, the dead lie on their side. Each attack style has its own blow: a lion rears and rakes a paw across, a
// zebra or horse drops its head and lashes out behind with both hind legs, an elephant dips its tusks and throws its
// head up, a wolf snaps, a scorpion's sting arcs over. Birds (0.21) spread their wings and beat them in the air (a few
// slow strokes in a glide), tuck their legs up, sit low on the water with the legs under it, duck tail-up to dabble,
// fold up on a perch, and a tom or peacock raises its tail in a fan; a swan rears with its wings out and beats with
// them. Far away, one stud-less mesh per colour group stands in for the whole animal. Also draws the small pieces hit
// effects are made of.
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

  // Scripted pictures: >= 0 holds every animal at this point of its attack (0..1 the windup, the blow lands at 1,
  // 1..2 the follow-through).
  float poseOverride = -1;

  enum class Fx { RoundPlate, Chip, Splat };
  void drawFx(BrickRenderer& r, Fx kind, foundry::compat::Matrix t, foundry::compat::Color c);

 private:
  enum class Role { Body, Neck, Head, Leg, Shin, Tail, Trunk, Ear, Claw, Stinger, Wing, Decor };
  struct Piece {
    int mesh = -1;
    foundry::compat::Color color{255, 255, 255, 255};
    bool wool = false;  // the "wool" colour group: not drawn on a shorn animal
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
    bool maleOnly = false, femaleOnly = false;  // drawn on one sex only (horns, udders)
    bool hasRear = false;
    foundry::compat::Vector3 rear{};
  };
  struct Rig {
    bool ok = false;
    std::vector<Part> parts;      // parents before children
    std::vector<Piece> far;
    std::string gait = "walk";
    float bodyWidth = 0.4f, height = 1, legLength = 0.5f;
    bool knees = false;                        // its legs bend (a "shin" part under each)
    foundry::compat::Vector3 frontHip{}, hindHip{};  // where the front and hind legs meet the body (the body tips about them)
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
