#include "render/SkyRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/util/Json.hpp"
#include "core/util/Utf8Path.hpp"
#include "scene/Obj.hpp"

using namespace foundry::compat;

namespace pb {

namespace {

bool loadMesh(const std::string& path, Mesh& out) {
  foundry::scene::ObjMesh obj;
  std::string err;
  if (!foundry::scene::loadObj(path, obj, err) || obj.positions.empty()) return false;
  Mesh m{};
  m.vertexCount = int(obj.positions.size() / 3);
  m.triangleCount = m.vertexCount / 3;
  const unsigned bytes = unsigned(obj.positions.size() * sizeof(float));
  m.vertices = static_cast<float*>(MemAlloc(bytes));
  m.normals = static_cast<float*>(MemAlloc(bytes));
  m.texcoords = static_cast<float*>(MemAlloc(unsigned(m.vertexCount * 2 * sizeof(float))));
  std::memcpy(m.vertices, obj.positions.data(), bytes);
  if (obj.normals.size() == obj.positions.size()) std::memcpy(m.normals, obj.normals.data(), bytes);
  UploadMesh(&m, false);
  out = m;
  return true;
}

Vector3 v3(DVec3 d) { return {float(d.x), float(d.y), float(d.z)}; }

// A frame: columns x, y, z scaled by s, then moved to o (raylib's Matrix lists rows).
Matrix frame(Vector3 x, Vector3 y, Vector3 z, float s, Vector3 o) {
  return Matrix{x.x * s, y.x * s, z.x * s, o.x, x.y * s, y.y * s, z.y * s, o.y, x.z * s, y.z * s, z.z * s, o.z, 0, 0, 0, 1};
}

// Lit evenly from all round, so a colour shows as itself (the lit shader keeps 70% of the ambient).
Lighting flat(float k) {
  Lighting L;
  L.sunCol = L.fillCol = {0, 0, 0};
  L.ambSky = L.ambGround = {k / 0.7f, k / 0.7f, k / 0.7f};
  return L;
}

}  // namespace

bool SkyRenderer::init(const std::string& root, std::string& errors) {
  shutdown();
  const auto path = [&](const char* rel) { return u8string(u8path(root) / u8path(rel)); };
  struct {
    const char* file;
    Mesh* mesh;
  } files[] = {{"art/sky/models/stars_bright.obj", &bright_}, {"art/sky/models/stars_mid.obj", &mid_},
               {"art/sky/models/stars_faint.obj", &faint_},   {"art/sky/models/constellation_lines.obj", &lines_},
               {"art/sky/models/moon.obj", &moon_},           {"art/sky/models/sun.obj", &sun_},
               {"art/sky/models/horizon.obj", &horizon_}};
  bool ok = true;
  for (auto& f : files)
    if (!loadMesh(path(f.file), *f.mesh)) {
      errors += std::string("can't load ") + f.file + "\n";
      ok = false;
    }
  json::Document doc;
  if (doc.loadFile(path("art/sky/constellations.json"), errors)) {
    for (json::Value c : doc.root().get("constellations").items()) {
      Constellation k;
      k.name = c.str("name");
      k.brightest = c.str("brightest");
      const json::Value d = c.get("dir");
      k.dir = {float(d.at(0).asNumber()), float(d.at(1).asNumber()), float(d.at(2).asNumber())};
      if (!k.name.empty()) constellations_.push_back(k);
    }
  }
  ok_ = ok;
  if (!ok) shutdown();
  return ok_;
}

void SkyRenderer::shutdown() {
  for (Mesh* m : {&bright_, &mid_, &faint_, &lines_, &moon_, &sun_, &horizon_})
    if (m->vertexCount > 0) {
      UnloadMesh(*m);
      *m = Mesh{};
    }
  constellations_.clear();
  ok_ = false;
}

void SkyRenderer::draw(BrickRenderer& r, Vector3 cam, const survival::SkyState& s, float night, Color skyCol,
                       bool lines) const {
  if (!ok_) return;
  // The stars turn with the sky.
  if (night > 0.02f) {
    const Matrix stars = frame(v3(s.ex), v3(s.ey), v3(s.ez), kRadius, cam);
    const float a = std::clamp(night, 0.0f, 1.0f);
    auto alpha = [&](float k) { return (unsigned char)std::clamp(255.0f * a * k, 0.0f, 255.0f); };
    if (lines) r.drawSky(lines_, stars, Color{70, 90, 140, alpha(0.55f)}, flat(1));
    r.drawSky(faint_, stars, Color{170, 180, 215, alpha(0.75f)}, flat(1));
    r.drawSky(mid_, stars, Color{225, 230, 250, alpha(0.95f)}, flat(1));
    r.drawSky(bright_, stars, Color{255, 250, 235, alpha(1.0f)}, flat(1));
  }
  // The sun: white-yellow high up, orange low down.
  {
    const Vector3 d = v3(s.sun);
    if (d.y > -0.15f) {
      const float low = 1.0f - std::clamp(d.y / 0.3f, 0.0f, 1.0f);
      const Color c{255, (unsigned char)(235 - 95 * low), (unsigned char)(170 - 120 * low), 255};
      const float dist = kRadius * 0.96f;
      const Vector3 up = std::abs(d.y) < 0.95f ? Vector3{0, 1, 0} : Vector3{1, 0, 0};
      Vector3 x{up.y * d.z - up.z * d.y, up.z * d.x - up.x * d.z, up.x * d.y - up.y * d.x};
      const float lx = std::sqrt(x.x * x.x + x.y * x.y + x.z * x.z);
      x = {x.x / lx, x.y / lx, x.z / lx};
      const Vector3 y{d.y * x.z - d.z * x.y, d.z * x.x - d.x * x.z, d.x * x.y - d.y * x.x};
      r.drawSky(sun_, frame(x, y, d, dist * 0.030f, {cam.x + d.x * dist, cam.y + d.y * dist, cam.z + d.z * dist}), c, flat(1));
    }
  }
  // The moon, lit by the sun, so it shows its phase. A little earthshine keeps the dark part just visible at night.
  {
    const Vector3 d = v3(s.moon);
    if (d.y > -0.15f) {
      Lighting L;
      L.sunDir = v3(s.sun);
      L.sunCol = {1.75f, 1.75f, 1.7f};
      L.fillCol = {0, 0, 0};
      const float earth = 0.05f * night;
      L.ambSky = L.ambGround = {earth, earth, earth * 1.2f};
      const float dist = kRadius * 0.94f;
      const unsigned char a = (unsigned char)(255 * std::clamp(0.35f + 0.65f * night, 0.0f, 1.0f));
      // Turned so the same face is always towards you: its axis up the sky.
      const Vector3 up{0, 1, 0};
      Vector3 x{up.y * d.z - up.z * d.y, up.z * d.x - up.x * d.z, up.x * d.y - up.y * d.x};
      const float lx = std::max(1e-4f, std::sqrt(x.x * x.x + x.y * x.y + x.z * x.z));
      x = {x.x / lx, x.y / lx, x.z / lx};
      const Vector3 y{d.y * x.z - d.z * x.y, d.z * x.x - d.x * x.z, d.x * x.y - d.y * x.x};
      r.drawSky(moon_, frame(x, y, d, dist * 0.026f, {cam.x + d.x * dist, cam.y + d.y * dist, cam.z + d.z * dist}),
                Color{222, 224, 232, a}, L);
    }
  }
  // Below the horizon, the sky's own colour.
  r.drawSky(horizon_, frame({1, 0, 0}, {0, 1, 0}, {0, 0, 1}, kRadius * 0.98f, cam), Color{skyCol.r, skyCol.g, skyCol.b, 255},
            flat(1));
}

const SkyRenderer::Constellation* SkyRenderer::near(const survival::SkyState& s, Vector3 dir, float maxDeg) const {
  const float cosMax = std::cos(maxDeg * 3.14159265f / 180);
  const Constellation* best = nullptr;
  float bestDot = cosMax;
  for (const Constellation& c : constellations_) {
    const DVec3 w = s.toLocal({c.dir.x, c.dir.y, c.dir.z});
    if (w.y < 0.05) continue;
    const float d = float(w.x) * dir.x + float(w.y) * dir.y + float(w.z) * dir.z;
    if (d > bestDot) {
      bestDot = d;
      best = &c;
    }
  }
  return best;
}

}  // namespace pb
