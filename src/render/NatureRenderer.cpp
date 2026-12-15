#include "render/NatureRenderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/util/Utf8Path.hpp"
#include "scene/Obj.hpp"
#include "world/Noise.hpp"

using namespace foundry::compat;

namespace pb {

namespace {

constexpr double kChunkM = world::kChunkCells * world::kCellM;
float kDummyVertex[3] = {0, 0, 0};
constexpr double kBuildBudgetMs = 3.0;  // merging per frame; the rest waits for the next frame

double nowMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Positions, normals and, if the file has vertex colours, a shade per vertex (the colour's red, 0..255).
bool loadObjArrays(const std::string& path, std::vector<float>& pos, std::vector<float>& nrm,
                   std::vector<std::uint8_t>& shade) {
  foundry::scene::ObjMesh obj;
  std::string err;
  if (!foundry::scene::loadObj(path, obj, err) || obj.positions.empty()) return false;
  pos = std::move(obj.positions);
  nrm = std::move(obj.normals);
  if (nrm.size() != pos.size()) nrm.assign(pos.size(), 0.0f);
  shade.clear();
  if (obj.colors.size() == pos.size()) {
    shade.reserve(pos.size() / 3);
    for (std::size_t i = 0; i < obj.colors.size(); i += 3)
      shade.push_back(std::uint8_t(std::lround(std::clamp(obj.colors[i], 0.0f, 1.0f) * 255.0f)));
  }
  return true;
}

Mesh upload(const std::vector<float>& pos, const std::vector<float>& nrm, const std::vector<std::uint8_t>& shade) {
  Mesh m{};
  m.vertexCount = int(pos.size() / 3);
  m.triangleCount = m.vertexCount / 3;
  const unsigned bytes = unsigned(pos.size() * sizeof(float));
  m.vertices = static_cast<float*>(MemAlloc(bytes));
  m.normals = static_cast<float*>(MemAlloc(bytes));
  m.texcoords = static_cast<float*>(MemAlloc(unsigned(m.vertexCount * 2 * sizeof(float))));
  std::memcpy(m.vertices, pos.data(), bytes);
  std::memcpy(m.normals, nrm.data(), bytes);
  if (!shade.empty()) {  // grey vertex colours: the shader multiplies them by the draw's colour
    m.colors = static_cast<unsigned char*>(MemAlloc(unsigned(m.vertexCount * 4)));
    for (int i = 0; i < m.vertexCount; ++i) {
      const unsigned char g = shade[std::size_t(i)];
      m.colors[i * 4] = m.colors[i * 4 + 1] = m.colors[i * 4 + 2] = g;
      m.colors[i * 4 + 3] = 255;
    }
  }
  UploadMesh(&m, false);
  return m;
}

Color mix(Color a, Color b, float t) {
  auto l = [t](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
  return {l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), a.a};
}

// Where a feature stands, relative to `o` (the renderer's origin, or a chunk's corner for a merged mesh).
Matrix featureMatrix(const world::Feature& f, DVec3 o) {
  return MatrixMultiply(MatrixMultiply(MatrixScale(f.scale, f.scale, f.scale), MatrixRotateY(f.yaw)),
                        MatrixTranslate(float(f.x - o.x), float(f.y - o.y), float(f.z - o.z)));
}

}  // namespace

int NatureRenderer::meshFor(const std::string& rel, const std::string& root, std::string& errors) {
  auto it = byPath_.find(rel);
  if (it != byPath_.end()) return it->second;
  Lods l;
  // The other levels live in models_far/ and models_lod2/ next to models/.
  const char* dirs[3] = {"/models/", "/models_far/", "/models_lod2/"};
  for (int k = 0; k < 3; ++k) {
    std::string p = rel;
    if (k > 0) {
      const auto at = p.find(dirs[0]);
      if (at == std::string::npos) continue;
      p.replace(at, std::strlen(dirs[0]), dirs[k]);
    }
    if (!loadObjArrays(u8string(u8path(root) / u8path(p)), l.pos[k], l.nrm[k], l.shade[k])) continue;
    l.gpu[k] = upload(l.pos[k], l.nrm[k], l.shade[k]);
    l.has[k] = true;
    if (k == 0) {  // only the middle and far versions are merged on the CPU
      l.pos[0].clear();
      l.nrm[0].clear();
      l.shade[0].clear();
    }
  }
  if (!l.has[0] && !l.has[1]) errors += rel + ": can't load\n";
  const int id = int(meshes_.size());
  meshes_.push_back(std::move(l));
  byPath_[rel] = id;
  return id;
}

bool NatureRenderer::init(const world::FeatureLibrary& features, const survival::Rules& rules, const std::string& root,
                          std::string& errors) {
  shutdown();
  defs_ = &features;
  for (const world::FeatureDef& d : features.defs()) {
    std::vector<Model> ms;
    for (const world::FeatureModel& fm : d.models)
      ms.push_back({meshFor(fm.mesh, root, errors), Color{fm.r, fm.g, fm.b, 255}, fm.leaves, fm.seasons});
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

void NatureRenderer::freeBatch(Batch& b) {
  if (b.has) {
    b.mesh.vertices = nullptr;  // the dummy (see build)
    UnloadMesh(b.mesh);
  }
  b.has = false;
}

void NatureRenderer::shutdown() {
  for (auto& [k, b] : batches_) freeBatch(b);
  batches_.clear();
  for (Lods& l : meshes_)
    for (int k = 0; k < 3; ++k)
      if (l.has[k]) UnloadMesh(l.gpu[k]);
  meshes_.clear();
  byPath_.clear();
  features_.clear();
  stations_.clear();
  stationsLit_.clear();
  ready_ = false;
}

bool NatureRenderer::look(const world::FeatureDef& d, const Model& m, const world::Feature& f, Color& c) const {
  c = m.color;
  if (!(m.seasons & f.inSeason)) return false;
  if (!m.leaves || f.leaves == world::LeafStage::Green) return true;
  // Each tree its own autumn colour, from its id.
  const std::uint64_t h = noise::mix64(f.id * 0x9e3779b97f4a7c15ull + 7);
  static const Color kAutumn[4] = {{214, 168, 50, 255}, {210, 112, 38, 255}, {176, 54, 38, 255}, {168, 128, 62, 255}};
  const Color fall = kAutumn[h % 4];
  const Color straw{172, 150, 92, 255};
  const bool withers = d.foliage == world::Foliage::Withers;
  switch (f.leaves) {
    case world::LeafStage::Budding: c = mix(m.color, Color{168, 204, 96, 255}, 0.55f); return true;
    case world::LeafStage::Turning: c = withers ? mix(m.color, straw, 0.5f) : mix(m.color, fall, (h >> 8) % 3 == 0 ? 0.15f : 0.6f); return true;
    case world::LeafStage::Autumn: c = withers ? mix(m.color, straw, 0.75f) : fall; return true;
    case world::LeafStage::Bare: c = straw; return withers;  // deciduous leaves have fallen
    default: return true;
  }
}

void NatureRenderer::drawModels(BrickRenderer& r, const std::vector<Model>& ms, Matrix t, int lod, float alpha,
                                float tint, Color tintColor, const world::Feature* f) {
  for (const Model& m : ms) {
    if (m.mesh < 0) continue;
    const Lods& l = meshes_[std::size_t(m.mesh)];
    const int k = l.has[lod] ? lod : l.has[0] ? 0 : l.has[1] ? 1 : -1;
    if (k < 0) continue;
    Color base = m.color;
    if (f && !look(defs_->def(f->def), m, *f, base)) continue;
    Color c = tint > 0 ? mix(base, tintColor, tint) : base;
    c.a = (unsigned char)std::lround(255 * std::clamp(alpha, 0.0f, 1.0f));
    r.drawMesh(l.gpu[k], t, c, 0.12f);
  }
}

void NatureRenderer::build(Batch& b, const std::vector<world::Feature>& list, DVec3 corner, int lod,
                           float chunkDistance, const Ranges& ranges) {
  std::vector<float> pos, nrm, uv;
  std::vector<std::uint8_t> col;
  for (const world::Feature& f : list) {
    if (f.def >= features_.size()) continue;
    const world::FeatureDef& def = defs_->def(f.def);
    if (def.height * f.scale < 1.0f && chunkDistance > ranges.small) continue;
    const Matrix t = featureMatrix(f, corner), rot = MatrixRotateY(f.yaw);
    for (const Model& m : features_[f.def]) {
      if (m.mesh < 0) continue;
      const Lods& l = meshes_[std::size_t(m.mesh)];
      // A group with nothing at this level (berries, crystals far away) just isn't there.
      const int k = l.has[lod] ? lod : lod == 1 && l.has[2] ? 2 : -1;
      if (k < 0) continue;
      Color mc;
      if (!look(def, m, f, mc)) continue;
      const std::vector<float>& P = l.pos[k];
      const std::vector<float>& N = l.nrm[k];
      const std::vector<std::uint8_t>& S = l.shade[k];
      for (std::size_t i = 0; i + 2 < P.size(); i += 3) {
        const Vector3 p = Vector3Transform({P[i], P[i + 1], P[i + 2]}, t);
        const Vector3 n = Vector3Transform({N[i], N[i + 1], N[i + 2]}, rot);
        pos.insert(pos.end(), {p.x, p.y, p.z});
        nrm.insert(nrm.end(), {n.x, n.y, n.z});
        if (S.empty()) {
          col.insert(col.end(), {mc.r, mc.g, mc.b, 255});
        } else {
          const unsigned g = S[i / 3];
          col.insert(col.end(), {std::uint8_t(mc.r * g / 255), std::uint8_t(mc.g * g / 255), std::uint8_t(mc.b * g / 255), 255});
        }
      }
    }
  }
  freeBatch(b);
  b.lod = lod;
  if (pos.empty()) return;
  uv.assign(pos.size() / 3 * 2, 0.0f);
  Vector3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
  for (std::size_t i = 0; i + 2 < pos.size(); i += 3) {
    lo = {std::min(lo.x, pos[i]), std::min(lo.y, pos[i + 1]), std::min(lo.z, pos[i + 2])};
    hi = {std::max(hi.x, pos[i]), std::max(hi.y, pos[i + 1]), std::max(hi.z, pos[i + 2])};
  }
  Mesh m{};
  m.vertexCount = int(pos.size() / 3);
  m.triangleCount = m.vertexCount / 3;
  m.vertices = pos.data();
  m.normals = nrm.data();
  m.texcoords = uv.data();
  m.colors = col.data();
  UploadMesh(&m, false);
  // The GPU has it now. DrawMesh only checks that vertices is set, so point it at a dummy and let the arrays go.
  m.vertices = kDummyVertex;
  m.normals = nullptr;
  m.texcoords = nullptr;
  m.colors = nullptr;
  b.mesh = m;
  b.has = true;
  b.lo = lo;
  b.hi = hi;
}

void NatureRenderer::drawChunk(BrickRenderer& r, std::uint64_t key, const std::vector<world::Feature>& list, Vector3 cam,
                               const Ranges& ranges) {
  if (!ready_ || list.empty()) return;
  const std::int64_t cx = std::int32_t(std::uint32_t(key >> 32)), cz = std::int32_t(std::uint32_t(key));
  const DVec3 o = r.originM(), corner{double(cx) * kChunkM, 0, double(cz) * kChunkM};
  const Vector3 at = r.rel(corner);  // the chunk's corner where it's drawn
  const float mx = at.x + float(kChunkM) * 0.5f - cam.x, mz = at.z + float(kChunkM) * 0.5f - cam.z;
  const float d = std::sqrt(mx * mx + mz * mz);
  const float half = float(kChunkM) * 0.71f;  // centre to corner
  if (d - half > ranges.far) return;

  // Near: each feature on its own, studs and all (the middle version for the ones a little further off).
  if (d - half < ranges.near) {
    for (const world::Feature& f : list) {
      if (f.def >= features_.size()) continue;
      const world::FeatureDef& def = defs_->def(f.def);
      const Vector3 p = r.rel({f.x, f.y, f.z});
      const float dx = p.x - cam.x, dz = p.z - cam.z;
      const float fd = std::sqrt(dx * dx + dz * dz);
      if (def.height * f.scale < 1.0f && fd > ranges.small) continue;
      const float h = def.height * f.scale, rad = std::max(def.radius * 3.0f, h * 0.6f) * f.scale + 0.5f;
      const BrickRenderer::Thing th(r, {p.x, p.y + h * 0.5f, p.z}, rad + h * 0.5f);
      if (!th) continue;
      drawModels(r, features_[f.def], featureMatrix(f, o), fd < ranges.near ? 0 : 1, 1, 0, WHITE, &f);
    }
    return;
  }

  // Middle and far: the whole chunk merged into one mesh.
  const int lod = d < ranges.middle ? 1 : 2;
  const bool small = d < ranges.small;
  std::uint64_t sig = 0xcbf29ce484222325ull;
  auto mixIn = [&](std::uint64_t v) {
    sig ^= v;
    sig *= 0x100000001b3ull;
  };
  mixIn(std::uint64_t(lod) | (small ? 16u : 0u));
  for (const world::Feature& f : list) mixIn((f.id * 31 + f.def) ^ (std::uint64_t(f.leaves) << 56) ^ (std::uint64_t(f.inSeason) << 60));
  Batch& b = batches_[key];
  b.lastFrame = frame_;
  if (b.signature != sig && (b.lod < 0 || buildMs_ < kBuildBudgetMs)) {
    const double t0 = nowMs();
    build(b, list, corner, lod, d, ranges);
    b.signature = sig;
    buildMs_ += nowMs() - t0;
  }
  // Merged meshes are made relative to the chunk's corner, and drawn moved there.
  if (!b.has) return;
  const BrickRenderer::Thing th(r, {b.lo.x + at.x, b.lo.y, b.lo.z + at.z}, {b.hi.x + at.x, b.hi.y, b.hi.z + at.z});
  if (!th) return;
  r.drawBatch(b.mesh, MatrixTranslate(at.x, at.y, at.z), 0.12f);
}

void NatureRenderer::endFrame() {
  ++frame_;
  buildMs_ = 0;
  if (frame_ % 60) return;
  for (auto it = batches_.begin(); it != batches_.end();) {
    if (it->second.lastFrame + 600 < frame_) {
      freeBatch(it->second);
      it = batches_.erase(it);
    } else {
      ++it;
    }
  }
}

void NatureRenderer::drawStation(BrickRenderer& r, survival::StationIndex def, Vector3 base, int rot, bool lit,
                                 float alpha, float tint, Color tintColor) {
  if (!ready_ || def >= stations_.size()) return;
  const BrickRenderer::Thing th(r, {base.x, base.y + 1, base.z}, 3);
  if (!th) return;
  const Matrix t = MatrixMultiply(MatrixRotateY(float(rot & 3) * 1.5707963f), MatrixTranslate(base.x, base.y, base.z));
  drawModels(r, stations_[def], t, 0, alpha, tint, tintColor);
  if (lit) drawModels(r, stationsLit_[def], t, 0, alpha, tint, tintColor);
}

void NatureRenderer::drawStationAt(BrickRenderer& r, survival::StationIndex def, Matrix t, bool lit, float alpha, float tint,
                                   Color tintColor) {
  if (!ready_ || def >= stations_.size()) return;
  const BrickRenderer::Thing th(r, {t.m12, t.m13 + 1, t.m14}, 3);
  if (!th) return;
  drawModels(r, stations_[def], t, 0, alpha, tint, tintColor);
  if (lit) drawModels(r, stationsLit_[def], t, 0, alpha, tint, tintColor);
}

}  // namespace pb
