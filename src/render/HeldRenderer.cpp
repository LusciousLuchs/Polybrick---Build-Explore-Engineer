#include "render/HeldRenderer.hpp"

#include <cmath>
#include <cstring>
#include <filesystem>

#include "core/util/Utf8Path.hpp"
#include "scene/Obj.hpp"

using namespace foundry::compat;

namespace pb {

namespace {

bool loadObjMesh(const std::string& path, Mesh& out) {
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

// Fixed colours; "head" takes the item's.
Color groupColor(const std::string& g, Color head) {
  if (g == "grip") return {94, 66, 48, 255};
  if (g == "string") return {235, 230, 215, 255};
  if (g == "shaft") return {170, 130, 80, 255};
  if (g == "fletch") return {90, 150, 70, 255};
  if (g == "rim") return {78, 78, 84, 255};
  return head;
}

const char* const kGroups[] = {"grip", "head", "string", "shaft", "fletch", "rim"};

Vector3 norm(Vector3 v) {
  const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
  return l > 1e-6f ? Vector3{v.x / l, v.y / l, v.z / l} : Vector3{0, 1, 0};
}
Vector3 cross(Vector3 a, Vector3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

}  // namespace

bool HeldRenderer::init(const std::string& gameRoot, std::string& errors) {
  shutdown();
  namespace fs = std::filesystem;
  const fs::path dir = u8path(gameRoot) / u8path("art/weapons/models");
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (e.path().extension() != ".obj") continue;
    const std::string stem = u8string(e.path().stem());
    for (const char* g : kGroups) {
      const std::string suffix = std::string("_") + g;
      if (stem.size() <= suffix.size() || stem.compare(stem.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
      Piece p;
      if (!loadObjMesh(u8string(e.path()), p.mesh)) {
        errors += "can't load " + u8string(e.path()) + "\n";
        break;
      }
      p.group = g;
      models_[stem.substr(0, stem.size() - suffix.size())].push_back(std::move(p));
      break;
    }
  }
  if (models_.empty()) errors += "no held models in " + u8string(dir) + "\n";
  return !models_.empty();
}

void HeldRenderer::shutdown() {
  for (auto& [k, v] : models_)
    for (Piece& p : v) UnloadMesh(p.mesh);
  models_.clear();
}

std::string HeldRenderer::modelFor(const survival::ItemDef& d) const {
  if (d.isTool && has(d.tool.kind)) return d.tool.kind;
  if (d.isShield && has("shield")) return "shield";
  if (d.isAmmo) {
    if (d.ammo.kind == "arrow" && has("arrow")) return "arrow";
    if (d.ammo.kind == "dart" && has("dart")) return "dart";
    if (d.ammo.kind == "javelin" && has("javelin")) return "javelin";
    if (d.ammo.kind == "shot" && has("stone")) return "stone";
  }
  return "item";
}

void HeldRenderer::draw(BrickRenderer& r, const std::string& model, const Frame& f, Color head, float s) const {
  const auto it = models_.find(model);
  if (it == models_.end()) return;
  const Matrix t{f.x.x * s, f.y.x * s, f.z.x * s, f.origin.x,
                 f.x.y * s, f.y.y * s, f.z.y * s, f.origin.y,
                 f.x.z * s, f.y.z * s, f.z.z * s, f.origin.z,
                 0, 0, 0, 1};
  for (const Piece& p : it->second) r.drawMesh(p.mesh, t, groupColor(p.group, head), p.group == "head" ? 0.6f : 0.25f);
}

HeldRenderer::Frame HeldRenderer::along(Vector3 origin, Vector3 dir) {
  Frame f;
  f.origin = origin;
  f.y = norm(dir);
  const Vector3 side = std::abs(f.y.y) > 0.98f ? Vector3{1, 0, 0} : Vector3{0, 1, 0};
  f.x = norm(cross(f.y, side));
  f.z = cross(f.x, f.y);
  return f;
}

}  // namespace pb
