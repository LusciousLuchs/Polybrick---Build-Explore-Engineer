#include "render/NatureRenderer.hpp"

#include <cmath>
#include <cstring>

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

Color mix(Color a, Color b, float t) {
  auto l = [t](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
  return {l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), a.a};
}

}  // namespace

int NatureRenderer::meshFor(const std::string& rel, const std::string& root, std::string& errors) {
  auto it = byPath_.find(rel);
  if (it != byPath_.end()) return it->second;
  MeshPair mp;
  mp.hasNear = loadObjMesh(u8string(u8path(root) / u8path(rel)), mp.near);
  // The far version lives in models_far/ next to models/.
  std::string far = rel;
  if (const auto p = far.find("/models/"); p != std::string::npos) far.replace(p, 8, "/models_far/");
  mp.hasFar = far != rel && loadObjMesh(u8string(u8path(root) / u8path(far)), mp.far);
  if (!mp.hasNear && !mp.hasFar) errors += rel + ": can't load\n";
  const int id = int(meshes_.size());
  meshes_.push_back(mp);
  byPath_[rel] = id;
  return id;
}

bool NatureRenderer::init(const world::FeatureLibrary& features, const survival::Rules& rules, const std::string& root,
                          std::string& errors) {
  shutdown();
  for (const world::FeatureDef& d : features.defs()) {
    std::vector<Model> ms;
    for (const world::FeatureModel& fm : d.models) ms.push_back({meshFor(fm.mesh, root, errors), Color{fm.r, fm.g, fm.b, 255}});
    features_.push_back(std::move(ms));
  }
  for (const survival::StationDef& d : rules.stations()) {
    std::vector<Model> ms, lit;
    for (const survival::StationModel& sm : d.models) ms.push_back({meshFor(sm.mesh, root, errors), Color{sm.r, sm.g, sm.b, 255}});
    for (const survival::StationModel& sm : d.modelsLit) lit.push_back({meshFor(sm.mesh, root, errors), Color{sm.r, sm.g, sm.b, 255}});
    stations_.push_back(std::move(ms));
    stationsLit_.push_back(std::move(lit));
  }
  ready_ = true;
  return errors.empty();
}

void NatureRenderer::shutdown() {
  for (MeshPair& m : meshes_) {
    if (m.hasNear) UnloadMesh(m.near);
    if (m.hasFar) UnloadMesh(m.far);
  }
  meshes_.clear();
  byPath_.clear();
  features_.clear();
  stations_.clear();
  stationsLit_.clear();
  ready_ = false;
}

void NatureRenderer::drawModels(BrickRenderer& r, const std::vector<Model>& ms, Matrix t, bool near, float alpha,
                                float tint, Color tintColor) {
  for (const Model& m : ms) {
    if (m.mesh < 0) continue;
    const MeshPair& mp = meshes_[std::size_t(m.mesh)];
    const Mesh* mesh = (near && mp.hasNear) || !mp.hasFar ? (mp.hasNear ? &mp.near : nullptr) : &mp.far;
    if (!mesh) continue;
    Color c = tint > 0 ? mix(m.color, tintColor, tint) : m.color;
    c.a = (unsigned char)std::lround(255 * std::clamp(alpha, 0.0f, 1.0f));
    r.drawMesh(*mesh, t, c, 0.12f);
  }
}

void NatureRenderer::drawFeature(BrickRenderer& r, const world::Feature& f, float distance, float detailDistance) {
  if (!ready_ || f.def >= features_.size()) return;
  const Matrix t = MatrixMultiply(MatrixMultiply(MatrixScale(f.scale, f.scale, f.scale), MatrixRotateY(f.yaw)),
                                  MatrixTranslate(float(f.x), float(f.y), float(f.z)));
  drawModels(r, features_[f.def], t, distance < detailDistance, 1, 0, WHITE);
}

void NatureRenderer::drawStation(BrickRenderer& r, survival::StationIndex def, Vector3 base, int rot, bool lit,
                                 float alpha, float tint, Color tintColor) {
  if (!ready_ || def >= stations_.size()) return;
  const Matrix t = MatrixMultiply(MatrixRotateY(float(rot & 3) * 1.5707963f), MatrixTranslate(base.x, base.y, base.z));
  drawModels(r, stations_[def], t, true, alpha, tint, tintColor);
  if (lit) drawModels(r, stationsLit_[def], t, true, alpha, tint, tintColor);
}

}  // namespace pb
