#include "game/Walker.hpp"

#include <algorithm>
#include <cmath>

namespace pb {

void Walker::look(float dx, float dy, float sensitivity, bool invertY) {
  const float s = 0.0024f * sensitivity;
  yaw -= dx * s;
  pitch += dy * s * (invertY ? 1.0f : -1.0f);
  pitch = std::clamp(pitch, -1.54f, 1.54f);
}

void Walker::setFlying(bool on) {
  flying = on;
  if (on) {
    vel.y = 0;
    grounded = false;
  }
}

DVec3 Walker::eye(bool headBob) const {
  return {pos.x, pos.y + kEyeHeight - crouch * 0.4 + (headBob ? std::sin(bob) * 0.03 : 0.0), pos.z};
}

DVec3 Walker::forward() const {
  return {std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
}

DVec3 Walker::flatForward() const { return {std::sin(yaw), 0, std::cos(yaw)}; }

bool Walker::step(const WalkInput& in, float dt, const SolidFn& solid, const WaterFn& water) {
  DVec3& p = pos;
  // In the water when it's up to the chest; on the swell, measured against the moving surface.
  const bool surface = std::isfinite(waterSurface);
  swimming = !flying && water &&
             (water({p.x, p.y + 0.9, p.z}) || (surface && p.y + 0.9 < waterSurface && water({p.x, -0.05, p.z})));
  sneaking = in.sneak && !flying;
  crouch += ((sneaking && !swimming ? 1.0f : 0.0f) - crouch) * std::min(1.0f, dt * 10);
  sprinting = in.sprint && canSprint && (flying || (in.forward > 0 && !swimming && !sneaking));
  const double speed = (flying ? (sprinting ? kFlySprint : kFly)
                       : swimming ? kSwim
                       : sprinting ? kSprint
                       : sneaking ? kWalk * 0.45
                                  : kWalk) * (flying ? 1.0 : speedScale);
  const double sy = std::sin(double(yaw)), cy = std::cos(double(yaw));
  DVec3 want{sy * in.forward + cy * in.side, 0, cy * in.forward - sy * in.side};
  const double len = std::sqrt(want.x * want.x + want.z * want.z);
  if (len > 1e-6) {
    want.x *= speed / std::max(1.0, len);
    want.z *= speed / std::max(1.0, len);
  }
  // Snappy on the ground and in the air when flying, floaty when falling and in water.
  const double accel = flying ? 10.0 : grounded ? 14.0 : swimming ? 4.0 : 2.5;
  vel.x += (want.x - vel.x) * std::min(1.0, accel * dt);
  vel.z += (want.z - vel.z) * std::min(1.0, accel * dt);

  bool jumped = false;
  if (flying) {
    const double up = (in.jump ? 1.0 : 0.0) - (in.sneak ? 1.0 : 0.0);
    vel.y += (up * speed * 0.8 - vel.y) * std::min(1.0, 10.0 * dt);
  } else if (swimming) {
    // Jump swims up (and out onto a bank), sneak dives; otherwise float with the head out, riding the swell.
    double target = -0.6;
    if (in.jump) target = 2.4;
    else if (in.sneak) target = -1.8;
    else if (surface) target = std::clamp((waterSurface - kFloatDepth - p.y) * 3.0, -1.2, 1.6);
    vel.y += (target - vel.y) * std::min(1.0, 3.0 * dt);
  } else {
    vel.y -= kGravity * dt;
    if (in.jump && grounded) {
      vel.y = kJumpSpeed;
      jumped = true;
    }
  }
  vel.y = std::max(vel.y, -40.0);

  // Move in small steps, one axis at a time; step up low ledges while on the ground.
  const double cx = swimming ? drift.x : 0.0, cz = swimming ? drift.z : 0.0;
  const int steps = std::max(1, int(std::ceil(std::max({std::abs(vel.x + cx), std::abs(vel.y), std::abs(vel.z + cz)}) * dt / 0.08)));
  const double h = dt / steps;
  bool landed = false;
  for (int i = 0; i < steps; ++i) {
    for (int axis = 0; axis < 2; ++axis) {
      // A current carries swimmers along with it.
      const double carry = swimming ? (axis == 0 ? drift.x : drift.z) : 0.0;
      const double dv = ((axis == 0 ? vel.x : vel.z) + carry) * h;
      if (dv == 0) continue;
      DVec3 np = p;
      (axis == 0 ? np.x : np.z) += dv;
      const DVec3 lo{np.x - kHalfWidth, np.y, np.z - kHalfWidth}, hi{np.x + kHalfWidth, np.y + kHeight, np.z + kHalfWidth};
      double top = 0;
      if (!solid(lo, hi, &top)) {
        p = np;
        continue;
      }
      const double rise = top - np.y;
      if ((grounded || swimming) && !flying && rise > 0 && rise <= kStepUp + 1e-6) {
        const DVec3 lo2{lo.x, top + 1e-4, lo.z}, hi2{hi.x, top + 1e-4 + kHeight, hi.z};
        if (!solid(lo2, hi2, nullptr)) {
          np.y = top + 1e-4;
          p = np;
          continue;
        }
      }
      (axis == 0 ? vel.x : vel.z) = 0;
    }
    const double dy = vel.y * h;
    if (dy == 0) continue;
    DVec3 np = p;
    np.y += dy;
    const DVec3 lo{np.x - kHalfWidth, np.y, np.z - kHalfWidth}, hi{np.x + kHalfWidth, np.y + kHeight, np.z + kHalfWidth};
    double top = 0;
    if (solid(lo, hi, &top)) {
      if (dy < 0) {
        p.y = std::max(p.y + dy, top + 1e-4);
        landed = true;
      }
      vel.y = 0;
    } else {
      p = np;
    }
  }
  // Grounded: something solid just under the feet.
  grounded = landed || solid({p.x - kHalfWidth, p.y - 0.03, p.z - kHalfWidth}, {p.x + kHalfWidth, p.y, p.z + kHalfWidth}, nullptr);
  const double hv = std::sqrt(vel.x * vel.x + vel.z * vel.z);
  if (grounded && !flying && hv > 0.5) bob += float(hv * dt * 2.2);
  return jumped;
}

}  // namespace pb
