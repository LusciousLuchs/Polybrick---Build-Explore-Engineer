// What a hit throws off, following the Blood effects setting (docs/ARCHITECTURE.md, hit effects):
//   Off       dust and chips in the animal's own colours; no blood, no splats.
//   Stylized  droplets shaped like tiny round plates that bounce, stack briefly and shrink away; small round splats.
//   Full      a spray of droplets and bigger splats that last about a minute.
// Animals that don't bleed red (giant insects) spill their own colour. Splats are flat round tiles on the ground with
// a cap on how many there are and how long they stay. Pieces are Blender-made (art/creatures/models/fx_*.obj).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "life/Ecosystem.hpp"
#include "render/CreatureRenderer.hpp"

namespace pb {

class HitEffects {
 public:
  enum class Blood { Off, Stylized, Full };
  static Blood bloodFrom(const std::string& setting);

  static constexpr std::size_t kMaxBits = 320, kMaxSplats = 64;

  // `body` is the animal's colour (chips), `blood` its blood colour.
  void spawn(const life::HitEvent& e, foundry::compat::Color body, foundry::compat::Color blood, Blood mode);
  void update(float dt, const std::function<double(double, double)>& groundY);
  // `camera`: where the renderer draws the camera (relative to its origin).
  void draw(BrickRenderer& r, CreatureRenderer& cr, foundry::compat::Vector3 camera, float maxDistance) const;
  void clear();
  std::size_t bits() const { return bits_.size(); }
  std::size_t splats() const { return splats_.size(); }

 private:
  struct Bit {
    foundry::compat::Vector3 p, v, axis;
    float angle = 0, spin = 0, size = 1, age = 0, life = 2;
    foundry::compat::Color c;
    CreatureRenderer::Fx kind = CreatureRenderer::Fx::RoundPlate;
    bool resting = false;
  };
  struct Splat {
    foundry::compat::Vector3 p;
    float yaw = 0, size = 1, age = 0, life = 20;
    foundry::compat::Color c;
  };
  float rand();
  void addSplat(foundry::compat::Vector3 at, float size, float life, foundry::compat::Color c);

  std::vector<Bit> bits_;
  std::vector<Splat> splats_;
  DVec3 anchor_{};  // world metres: bits and splats are kept relative to it
  std::uint64_t rng_ = 0x9E3779B97F4A7C15ull;
};

}  // namespace pb
