// Draws open water: the sea, rivers and lakes, with the swell of world/Waves moving the surface near the camera and
// tilting it everywhere, the sky reflected more at grazing angles, a glint of the sun, colour from the depth, foam
// where the water meets the shore and on the crests of a rough sea, and ripples that run downstream on rivers.
//
// The surface data and rings of mesh come from world::WaterSurface; this uploads them when they change and sets the
// shader's uniforms (PolyBrick's `water` shader, precompiled in Foundry like the others).
#pragma once

#include <array>
#include <memory>

#include "compat/raylib.hpp"
#include "render/BrickRenderer.hpp"
#include "world/WaterSurface.hpp"
#include "world/Waves.hpp"

namespace pb {

class WaterRenderer {
 public:
  WaterRenderer() = default;
  ~WaterRenderer() { shutdown(); }
  WaterRenderer(const WaterRenderer&) = delete;
  WaterRenderer& operator=(const WaterRenderer&) = delete;

  bool init(const world::Terrain& terrain, std::uint64_t seed);
  void shutdown();
  bool ready() const { return ready_; }
  const world::Waves& waves() const { return waves_; }

  // Keeps the surface around the camera (metres) up to date: new and changed ground first, then the rings of mesh.
  // `loading`: the world is still being made around the player, so spend longer on it.
  void update(DVec3 cam, float distance, double dt, bool loading);
  // `warmth`: 0 for cold water (grey-green), 1 for tropical (turquoise).
  void draw(BrickRenderer& r, const Lighting& L, double worldTime, float warmth);

 private:
  void rebuild(int level);

  world::Waves waves_;
  std::unique_ptr<world::WaterSurface> surface_;
  std::array<foundry::compat::Mesh, world::WaterSurface::kLevels> meshes_{};
  std::array<bool, world::WaterSurface::kLevels> has_{};
  std::array<double, world::WaterSurface::kLevels> sinceBuild_{};
  std::int64_t ai_ = 0, aj_ = 0;  // the anchor the meshes were built round (steps)
  bool built_ = false;
  int levels_ = 0;
  foundry::compat::Shader shader_{};
  foundry::compat::Material mat_{};
  foundry::compat::Texture2D noise_{};
  int locView_ = -1, locLight_ = -1, locLightCol_ = -1, locAmbSky_ = -1, locAmbGround_ = -1, locFog_ = -1,
      locFogParam_ = -1, locWaves_ = -1, locRipples_ = -1, locFlowTime_ = -1, locFoamShift_ = -1, locDeep_ = -1,
      locShallow_ = -1, locSkyTop_ = -1, locFoamCol_ = -1, locWaveFade_ = -1;
  bool ready_ = false;
};

}  // namespace pb
