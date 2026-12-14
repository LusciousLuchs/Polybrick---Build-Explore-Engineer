// The sky: the sun, the moon in its phase, the stars and the constellations (art/sky, made in Blender), drawn far
// off round the camera before the world. Where everything is comes from survival::skyAt.
#pragma once

#include <string>
#include <vector>

#include "render/BrickRenderer.hpp"
#include "survival/Sky.hpp"

namespace pb {

class SkyRenderer {
 public:
  struct Constellation {
    std::string name, brightest;
    foundry::compat::Vector3 dir{};  // middle, in equatorial axes
  };

  bool init(const std::string& gameRoot, std::string& errors);
  void shutdown();
  bool ready() const { return ok_; }

  // night: 0 by day, 1 at the dead of night; skyCol: the sky's colour now (the bowl under the horizon takes it).
  void draw(BrickRenderer& r, foundry::compat::Vector3 cam, const survival::SkyState& s, float night,
            foundry::compat::Color skyCol, bool lines) const;
  // The constellation nearest `dir` (a unit world direction), within maxDeg and above the horizon; null if none.
  const Constellation* near(const survival::SkyState& s, foundry::compat::Vector3 dir, float maxDeg) const;
  const std::vector<Constellation>& constellations() const { return constellations_; }

  static constexpr float kRadius = 900;  // metres: inside the far plane, beyond everything else

 private:
  foundry::compat::Mesh bright_{}, mid_{}, faint_{}, lines_{}, moon_{}, sun_{}, horizon_{};
  std::vector<Constellation> constellations_;
  bool ok_ = false;
};

}  // namespace pb
