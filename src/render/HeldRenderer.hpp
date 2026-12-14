// Draws what the player holds and what bows and slings shoot, from the Blender-made models in art/weapons. Each model
// is a few meshes, one per colour group: "grip" and the fixed colours are drawn as they are, "head" in the item's own
// colour (copper, bronze, stone, wood). A frame says where the model's axes go: x is the edge side, y along the handle,
// z across; the origin is the grip.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "render/BrickRenderer.hpp"
#include "survival/Rules.hpp"

namespace pb {

class HeldRenderer {
 public:
  struct Frame {
    foundry::compat::Vector3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};  // where the model's axes point (unit, right-handed)
    foundry::compat::Vector3 origin{};                             // where its grip goes, metres
  };

  bool init(const std::string& gameRoot, std::string& errors);
  void shutdown();
  bool ready() const { return !models_.empty(); }

  // The model for an item: its tool kind (sword, bow, ...), "arrow" or "stone" for ammo, else "item".
  std::string modelFor(const survival::ItemDef& d) const;
  bool has(const std::string& model) const { return models_.count(model) != 0; }
  void draw(BrickRenderer& r, const std::string& model, const Frame& f, foundry::compat::Color head, float scale = 1) const;

  // A frame whose y points along `dir` (an arrow in flight).
  static Frame along(foundry::compat::Vector3 origin, foundry::compat::Vector3 dir);

 private:
  struct Piece {
    foundry::compat::Mesh mesh{};
    std::string group;
  };
  std::unordered_map<std::string, std::vector<Piece>> models_;
};

}  // namespace pb
