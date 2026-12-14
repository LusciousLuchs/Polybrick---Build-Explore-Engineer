#include "render/HitEffects.hpp"

#include <algorithm>
#include <cmath>

using namespace foundry::compat;

namespace pb {

namespace {
constexpr float kGravity = 16.0f;
}  // namespace

HitEffects::Blood HitEffects::bloodFrom(const std::string& s) {
  if (s == "off") return Blood::Off;
  if (s == "full") return Blood::Full;
  return Blood::Stylized;
}

float HitEffects::rand() {
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 7;
  rng_ ^= rng_ << 17;
  return float(rng_ >> 40) / float(1u << 24);
}

void HitEffects::clear() {
  bits_.clear();
  splats_.clear();
}

void HitEffects::spawn(const life::HitEvent& e, Color body, Color blood, Blood mode) {
  // Pieces are kept relative to an anchor near where they fly, so they stay precise far from the world's middle.
  if (bits_.empty() && splats_.empty()) {
    anchor_ = {std::round(e.point.x), 0, std::round(e.point.z)};
  } else if (std::abs(e.point.x - anchor_.x) > 500 || std::abs(e.point.z - anchor_.z) > 500) {
    const DVec3 a{std::round(e.point.x), 0, std::round(e.point.z)};
    const float sx = float(anchor_.x - a.x), sz = float(anchor_.z - a.z);
    for (Bit& b : bits_) b.p = {b.p.x + sx, b.p.y, b.p.z + sz};
    for (Splat& sp : splats_) sp.p = {sp.p.x + sx, sp.p.y, sp.p.z + sz};
    anchor_ = a;
  }
  const Vector3 at{float(e.point.x - anchor_.x), float(e.point.y), float(e.point.z - anchor_.z)};
  const Vector3 dir{float(e.dir.x), float(e.dir.y), float(e.dir.z)};
  const bool chips = mode == Blood::Off;
  int n = chips ? 6 + int(e.damage * 0.2f) : mode == Blood::Full ? 12 + int(e.damage * 0.8f) : 6 + int(e.damage * 0.35f);
  if (e.killed) n += chips ? 4 : 8;
  n = std::min(n, chips ? 14 : mode == Blood::Full ? 36 : 18);
  const float speed = mode == Blood::Full ? 4.5f : 3.0f;
  for (int i = 0; i < n && bits_.size() < kMaxBits; ++i) {
    Bit b;
    b.p = {at.x + (rand() - 0.5f) * 0.15f, at.y + (rand() - 0.5f) * 0.15f, at.z + (rand() - 0.5f) * 0.15f};
    // Out along the blow, spread, and up.
    const float s = speed * (0.4f + rand() * 0.8f);
    b.v = {dir.x * s + (rand() - 0.5f) * 2.4f, 1.5f + rand() * 2.5f, dir.z * s + (rand() - 0.5f) * 2.4f};
    b.axis = Vector3Normalize({rand() - 0.5f, rand() - 0.5f, rand() - 0.5f});
    b.angle = rand() * 6.28f;
    b.spin = (rand() - 0.5f) * 14;
    if (chips) {
      b.kind = CreatureRenderer::Fx::Chip;
      const bool dust = rand() < 0.4f;
      const Color dustC{150, 140, 124, 255};
      b.c = dust ? dustC : body;
      b.size = 0.18f + rand() * 0.14f;
      b.life = 1.2f + rand() * 1.2f;
    } else {
      b.kind = CreatureRenderer::Fx::RoundPlate;
      const float shade = 0.85f + rand() * 0.3f;
      b.c = {(unsigned char)std::min(255.0f, blood.r * shade), (unsigned char)std::min(255.0f, blood.g * shade),
             (unsigned char)std::min(255.0f, blood.b * shade), 255};
      b.size = (mode == Blood::Full ? 0.16f : 0.22f) + rand() * 0.12f;
      b.life = (mode == Blood::Full ? 3.5f : 1.8f) + rand() * 1.5f;
    }
    bits_.push_back(b);
  }
  if (!chips) {
    // Splats under the hit, and a little way along the blow.
    const int splats = mode == Blood::Full ? 2 + (e.killed ? 2 : 0) : 1;
    for (int i = 0; i < splats; ++i) {
      const float along = 0.2f + float(i) * 0.45f + rand() * 0.3f;
      const Vector3 p{at.x + dir.x * along + (rand() - 0.5f) * 0.3f, at.y, at.z + dir.z * along + (rand() - 0.5f) * 0.3f};
      const float size = mode == Blood::Full ? 0.8f + rand() * 0.5f : 0.4f + rand() * 0.25f;
      Color c = blood;
      c.r = (unsigned char)(c.r * 0.8f);
      c.g = (unsigned char)(c.g * 0.8f);
      c.b = (unsigned char)(c.b * 0.8f);
      addSplat(p, size, mode == Blood::Full ? 60.0f : 20.0f, c);  // full: about a minute; stylized: twenty seconds
    }
  }
}

void HitEffects::addSplat(Vector3 at, float size, float life, Color c) {
  if (splats_.size() >= kMaxSplats) splats_.erase(splats_.begin());
  Splat s;
  s.p = at;
  s.p.y = -1e9f;  // set on the ground in update()
  s.yaw = rand() * 6.28f;
  s.size = size;
  s.life = life;
  s.c = c;
  splats_.push_back(s);
}

void HitEffects::update(float dt, const std::function<double(double, double)>& groundY) {
  for (Splat& s : splats_) {
    if (s.p.y < -1e8f) s.p.y = float(groundY(anchor_.x + s.p.x, anchor_.z + s.p.z));
    s.age += dt;
  }
  splats_.erase(std::remove_if(splats_.begin(), splats_.end(), [](const Splat& s) { return s.age > s.life; }), splats_.end());

  for (std::size_t i = 0; i < bits_.size(); ++i) {
    Bit& b = bits_[i];
    b.age += dt;
    if (b.resting) continue;
    b.v.y -= kGravity * dt;
    b.p = {b.p.x + b.v.x * dt, b.p.y + b.v.y * dt, b.p.z + b.v.z * dt};
    b.angle += b.spin * dt;
    // The ground, or the top of a piece already lying there (they stack).
    float floor = float(groundY(anchor_.x + b.p.x, anchor_.z + b.p.z));
    for (std::size_t j = 0; j < bits_.size(); ++j) {
      const Bit& o = bits_[j];
      if (j == i || !o.resting) continue;
      const float dx = o.p.x - b.p.x, dz = o.p.z - b.p.z, r = 0.15f * (o.size + b.size);
      if (dx * dx + dz * dz < r * r) floor = std::max(floor, o.p.y + float(kPlateM) * o.size);
    }
    if (b.p.y <= floor && b.v.y < 0) {
      b.p.y = floor;
      if (std::abs(b.v.y) > 1.2f) {  // bounce
        b.v = {b.v.x * 0.5f, -b.v.y * 0.32f, b.v.z * 0.5f};
        b.spin *= 0.5f;
      } else {  // settle flat
        b.resting = true;
        b.v = {0, 0, 0};
        b.axis = {0, 1, 0};
      }
    }
  }
  bits_.erase(std::remove_if(bits_.begin(), bits_.end(), [](const Bit& b) { return b.age > b.life; }), bits_.end());
}

void HitEffects::draw(BrickRenderer& r, CreatureRenderer& cr, Vector3 cam, float maxDistance) const {
  // Where the anchor is drawn: every piece is moved by it.
  const Vector3 o = r.rel(anchor_);
  auto near = [&](Vector3 p) {
    const float dx = p.x - cam.x, dz = p.z - cam.z;
    return dx * dx + dz * dz < maxDistance * maxDistance && r.inView(p, 1.0f);
  };
  for (const Bit& bit : bits_) {
    Bit b = bit;
    b.p = {b.p.x + o.x, b.p.y, b.p.z + o.z};
    if (!near(b.p)) continue;
    // Shrink away at the end.
    const float k = b.size * std::clamp((b.life - b.age) / 0.4f, 0.0f, 1.0f);
    if (k <= 0.01f) continue;
    const Matrix t = MatrixMultiply(MatrixMultiply(MatrixScale(k, k, k), (b.resting ? MatrixIdentity() : MatrixRotate(b.axis, b.angle))),
                                    MatrixTranslate(b.p.x, b.p.y + (b.resting ? float(kPlateM) * k * 0.5f : 0), b.p.z));
    cr.drawFx(r, b.kind, t, b.c);
  }
  for (const Splat& sp : splats_) {
    Splat s = sp;
    s.p = {s.p.x + o.x, s.p.y, s.p.z + o.z};
    if (s.p.y < -1e8f || !near(s.p)) continue;
    const float k = s.size * std::clamp((s.life - s.age) / 3.0f, 0.0f, 1.0f) * std::min(1.0f, s.age * 6 + 0.3f);
    if (k <= 0.01f) continue;
    const Matrix t = MatrixMultiply(MatrixMultiply(MatrixScale(k, 1, k), MatrixRotateY(s.yaw)), MatrixTranslate(s.p.x, s.p.y + 0.012f, s.p.z));
    cr.drawFx(r, CreatureRenderer::Fx::Splat, t, s.c);
  }
}

}  // namespace pb
