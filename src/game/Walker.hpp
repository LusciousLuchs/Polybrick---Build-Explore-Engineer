// A first-person body: walking, sprinting, sneaking, jumping, swimming and flying, with collision against whatever the
// mode says is solid. Survival and creative both walk with it, so moving feels and responds to the controls the same
// in every mode. It reads no input itself: the mode turns the player's bindings into a WalkInput.
#pragma once

#include <functional>
#include <limits>

#include "core/Lattice.hpp"

namespace pb {

struct WalkInput {
  double forward = 0, side = 0;  // -1..1 each; side +1 is left
  bool jump = false;             // jump; swim up; fly up
  bool sprint = false;
  bool sneak = false;            // sneak; fly down
};

class Walker {
 public:
  static constexpr double kHalfWidth = 0.3, kHeight = 1.8, kEyeHeight = 1.62,
                          kStepUp = 0.37;  // a brick: walk up steps without jumping
  static constexpr double kGravity = 22.0, kJumpSpeed = 6.6, kWalk = 4.3, kSprint = 6.6, kSwim = 2.6, kFly = 9.0,
                          kFlySprint = 22.0;

  // Is anything solid in this box (metres)? If so, *top (when given) is the highest top among what was hit.
  using SolidFn = std::function<bool(DVec3 lo, DVec3 hi, double* top)>;
  using WaterFn = std::function<bool(DVec3 p)>;

  DVec3 pos;                     // feet, metres
  DVec3 vel;
  float yaw = 0, pitch = 0;      // radians; yaw 0 looks along +z
  bool grounded = false, swimming = false, sprinting = false, sneaking = false, flying = false;
  bool canSprint = true;         // survival: false when out of stamina
  double speedScale = 1;         // survival: heavy armour, or a raised shield, slows you
  float bob = 0, crouch = 0;
  // Set by the mode each frame: the height of the water's surface where the body is (metres; NaN where there's no open
  // water), so a swimmer floats with their head out and rides the swell; and the current (metres per second), which
  // carries a swimmer along.
  double waterSurface = std::numeric_limits<double>::quiet_NaN();
  DVec3 drift{};
  static constexpr double kFloatDepth = 1.3;  // how far the feet hang below the surface when floating

  // Mouse look.
  void look(float dx, float dy, float sensitivity, bool invertY);
  // One frame of movement. Returns true if the body jumped (survival charges stamina for it).
  bool step(const WalkInput& in, float dt, const SolidFn& solid, const WaterFn& water = {});
  // Fly mode: on, off, or the other way. Landing doesn't end it; toggling does.
  void setFlying(bool on);

  DVec3 eye(bool headBob = true) const;
  DVec3 forward() const;  // where you look
  DVec3 flatForward() const;
};

}  // namespace pb
