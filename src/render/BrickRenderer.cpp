#include "render/BrickRenderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>

#include "PbShaders.hpp"
#include "core/util/Utf8Path.hpp"
#include "scene/Obj.hpp"

using namespace foundry::compat;

namespace pb {

namespace {

constexpr Color kSky{186, 212, 236, 255};
constexpr float kGroundHalf = 600.0f;  // metres
constexpr float kAbsSpec = 0.45f;

Mesh meshFromObj(const foundry::scene::ObjMesh& o) {
  Mesh m{};
  m.vertexCount = int(o.positions.size() / 3);
  m.triangleCount = m.vertexCount / 3;
  const unsigned bytes = unsigned(o.positions.size() * sizeof(float));
  m.vertices = static_cast<float*>(MemAlloc(bytes));
  m.normals = static_cast<float*>(MemAlloc(bytes));
  m.texcoords = static_cast<float*>(MemAlloc(unsigned(m.vertexCount * 2 * sizeof(float))));
  std::memcpy(m.vertices, o.positions.data(), bytes);
  if (o.normals.size() == o.positions.size()) std::memcpy(m.normals, o.normals.data(), bytes);
  UploadMesh(&m, false);
  return m;
}

bool loadMesh(const std::string& root, const std::string& rel, Mesh& out, std::string& errors) {
  if (rel.empty()) return false;
  foundry::scene::ObjMesh obj;
  std::string err;
  std::string path = u8string(u8path(root) / u8path(rel));
  if (!foundry::scene::loadObj(path, obj, err) || obj.positions.empty()) {
    errors += rel + ": " + (err.empty() ? "empty mesh" : err) + "\n";
    return false;
  }
  out = meshFromObj(obj);
  return true;
}

// One stud of the ground, tiled: a flat plate colour with a raised, lit stud in the middle.
Texture2D makeStudTexture() {
  const int N = 64;
  Image img = GenImageColor(N, N, Color{86, 136, 74, 255});
  ImageDrawRectangle(&img, 0, 0, N, 1, Color{74, 120, 63, 255});
  ImageDrawRectangle(&img, 0, 0, 1, N, Color{74, 120, 63, 255});
  ImageDrawCircle(&img, N / 2 + 2, N / 2 + 2, 19, Color{66, 108, 56, 255});   // shadow side
  ImageDrawCircle(&img, N / 2, N / 2, 19, Color{98, 152, 84, 255});           // stud side
  ImageDrawCircle(&img, N / 2 - 1, N / 2 - 1, 16, Color{104, 160, 89, 255});  // stud top
  ImageDrawCircle(&img, N / 2 - 6, N / 2 - 6, 4, Color{122, 176, 106, 255});  // highlight
  Texture2D t = LoadTextureFromImage(img);
  UnloadImage(img);
  GenTextureMipmaps(&t);
  SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
  return t;
}

Mesh makeGroundMesh() {
  const float S = kGroundHalf;
  const float V[6][2] = {{-S, -S}, {S, S}, {S, -S}, {-S, -S}, {-S, S}, {S, S}};
  Mesh m{};
  m.vertexCount = 6;
  m.triangleCount = 2;
  m.vertices = static_cast<float*>(MemAlloc(18 * sizeof(float)));
  m.normals = static_cast<float*>(MemAlloc(18 * sizeof(float)));
  m.texcoords = static_cast<float*>(MemAlloc(12 * sizeof(float)));
  for (int i = 0; i < 6; ++i) {
    m.vertices[i * 3] = V[i][0];
    m.vertices[i * 3 + 2] = V[i][1];
    m.normals[i * 3 + 1] = 1;
    m.texcoords[i * 2] = V[i][0] / float(kStudM);  // one stud per texture repeat
    m.texcoords[i * 2 + 1] = V[i][1] / float(kStudM);
  }
  UploadMesh(&m, false);
  return m;
}

Color mix(Color a, Color b, float t) {
  auto l = [t](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
  return {l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), a.a};
}

}  // namespace

bool BrickRenderer::LitShader::load(const char* vs, const char* fs) {
  shader = LoadShaderFromMemory(vs, fs);
  if (!IsShaderReady(shader)) return false;
  shader.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(shader, "matModel");
  shader.locs[SHADER_LOC_MATRIX_NORMAL] = GetShaderLocation(shader, "matNormal");
  locView = GetShaderLocation(shader, "viewPos");
  locSpec = GetShaderLocation(shader, "spec");
  locLight = GetShaderLocation(shader, "lightDir");
  locLightCol = GetShaderLocation(shader, "lightCol");
  locFill = GetShaderLocation(shader, "fillDir");
  locFillCol = GetShaderLocation(shader, "fillCol");
  locAmbSky = GetShaderLocation(shader, "ambSky");
  locAmbGround = GetShaderLocation(shader, "ambGround");
  locFog = GetShaderLocation(shader, "fogColor");
  locFogParam = GetShaderLocation(shader, "fogParam");
  locNLamps = GetShaderLocation(shader, "nLamps");
  auto arrayLoc = [&](const char* name) {
    int l = GetShaderLocation(shader, name);
    if (l < 0) l = GetShaderLocation(shader, (std::string(name) + "[0]").c_str());
    return l;
  };
  locLampPos = arrayLoc("lampPos");
  locLampCol = arrayLoc("lampCol");
  locLampDir = arrayLoc("lampDir");
  mat = LoadMaterialDefault();
  mat.shader = shader;
  ok = true;
  return true;
}

void BrickRenderer::LitShader::unload() {
  if (!ok) return;
  UnloadMaterial(mat);
  UnloadShader(shader);
  ok = false;
}

void BrickRenderer::LitShader::setLighting(const ViewSettings& view, const Lighting& L, Vector3 camPos) {
  if (!ok) return;
  auto v3 = [](Vector3 v) { return std::array<float, 3>{v.x, v.y, v.z}; };
  const auto v = v3(camPos), sun = v3(L.sunDir), sunCol = v3(L.sunCol), fill = v3(L.fillDir), fillCol = v3(L.fillCol),
             sky = v3(L.ambSky), gnd = v3(L.ambGround);
  const float fogC[3] = {L.sky.r / 255.f, L.sky.g / 255.f, L.sky.b / 255.f};
  const float fogStart = view.viewDistance * 0.35f;
  const float fog[3] = {fogStart, view.viewDistance - fogStart, 1.0f};
  SetShaderValue(shader, locView, v.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locLight, sun.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locLightCol, sunCol.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locFill, fill.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locFillCol, fillCol.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locAmbSky, sky.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locAmbGround, gnd.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locFog, fogC, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader, locFogParam, fog, SHADER_UNIFORM_VEC3);
  const int lamps = (locLampPos >= 0 && locLampCol >= 0 && locLampDir >= 0) ? int(std::min<std::size_t>(L.lamps.size(), 16)) : 0;
  if (lamps > 0) {
    float pos[16 * 4], col[16 * 4], dir[16 * 4];
    for (int i = 0; i < lamps; ++i) {
      const Lamp& l = L.lamps[std::size_t(i)];
      pos[i * 4] = l.pos.x; pos[i * 4 + 1] = l.pos.y; pos[i * 4 + 2] = l.pos.z; pos[i * 4 + 3] = l.reach;
      col[i * 4] = l.color.x; col[i * 4 + 1] = l.color.y; col[i * 4 + 2] = l.color.z; col[i * 4 + 3] = 1;
      dir[i * 4] = 0; dir[i * 4 + 1] = -1; dir[i * 4 + 2] = 0; dir[i * 4 + 3] = -2;  // all directions
    }
    SetShaderValueV(shader, locLampPos, pos, SHADER_UNIFORM_VEC4, lamps);
    SetShaderValueV(shader, locLampCol, col, SHADER_UNIFORM_VEC4, lamps);
    SetShaderValueV(shader, locLampDir, dir, SHADER_UNIFORM_VEC4, lamps);
  }
  SetShaderValue(shader, locNLamps, &lamps, SHADER_UNIFORM_INT);
}

bool BrickRenderer::init(const PartLibrary& lib, const std::string& gameRoot, std::string& errors) {
  lib_ = &lib;
  // Single meshes use `litvc` too (a mesh with no vertex colours is white): it takes the sun's shadows.
  lit_ = LoadShaderFromMemory(kPb_litvc_vs, kPb_litvc_fs);
  if (!IsShaderReady(lit_)) {
    errors += "the lit shader failed to load\n";
    return false;
  }
  lit_.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(lit_, "matModel");
  lit_.locs[SHADER_LOC_MATRIX_NORMAL] = GetShaderLocation(lit_, "matNormal");
  locView_ = GetShaderLocation(lit_, "viewPos");
  locSpec_ = GetShaderLocation(lit_, "spec");
  locLight_ = GetShaderLocation(lit_, "lightDir");
  locLightCol_ = GetShaderLocation(lit_, "lightCol");
  locFill_ = GetShaderLocation(lit_, "fillDir");
  locFillCol_ = GetShaderLocation(lit_, "fillCol");
  locAmbSky_ = GetShaderLocation(lit_, "ambSky");
  locAmbGround_ = GetShaderLocation(lit_, "ambGround");
  locFog_ = GetShaderLocation(lit_, "fogColor");
  locFogParam_ = GetShaderLocation(lit_, "fogParam");
  locNLamps_ = GetShaderLocation(lit_, "nLamps");
  auto arrayLoc = [&](const char* name) {
    int l = GetShaderLocation(lit_, name);
    if (l < 0) l = GetShaderLocation(lit_, (std::string(name) + "[0]").c_str());
    return l;
  };
  locLampPos_ = arrayLoc("lampPos");
  locLampCol_ = arrayLoc("lampCol");
  locLampDir_ = arrayLoc("lampDir");

  mat_ = LoadMaterialDefault();
  mat_.shader = lit_;
  defaultTex_ = mat_.maps[MATERIAL_MAP_DIFFUSE].texture;
  if (!batch_.load(kPb_litvc_vs, kPb_litvc_fs)) errors += "the batch shader failed to load\n";
  if (!terrain_.load(kPb_terrain_vs, kPb_terrain_fs)) errors += "the terrain shader failed to load\n";
  groundMat_ = LoadMaterialDefault();
  groundMat_.shader = lit_;
  studTex_ = makeStudTexture();
  groundMat_.maps[MATERIAL_MAP_DIFFUSE].texture = studTex_;
  ground_ = makeGroundMesh();
  box_ = GenMeshCube(1, 1, 1);
  UploadMesh(&box_, false);

  meshes_.assign(lib.partCount(), {});
  for (std::size_t i = 0; i < lib.partCount(); ++i) {
    const PartDef& d = lib.part(PartIndex(i));
    PartMesh& pm = meshes_[i];
    pm.hasNear = loadMesh(gameRoot, d.mesh, pm.near, errors);
    pm.hasFar = loadMesh(gameRoot, d.meshFar, pm.far, errors);
    for (const MeshLayer& l : d.layers) {
      LayerMesh lm;
      lm.hasNear = loadMesh(gameRoot, l.mesh, lm.near, errors);
      lm.hasFar = l.meshFar != l.mesh && loadMesh(gameRoot, l.meshFar, lm.far, errors);
      pm.layers.push_back(lm);
    }
  }
  ready_ = true;
  return true;
}

void BrickRenderer::shutdown() {
  if (!ready_) return;
  for (PartMesh& pm : meshes_) {
    if (pm.hasNear) UnloadMesh(pm.near);
    if (pm.hasFar) UnloadMesh(pm.far);
    for (LayerMesh& lm : pm.layers) {
      if (lm.hasNear) UnloadMesh(lm.near);
      if (lm.hasFar) UnloadMesh(lm.far);
    }
  }
  meshes_.clear();
  UnloadMesh(ground_);
  UnloadMesh(box_);
  UnloadTexture(studTex_);
  UnloadMaterial(mat_);
  UnloadMaterial(groundMat_);
  UnloadShader(lit_);
  batch_.unload();
  terrain_.unload();
  ready_ = false;
}

void BrickRenderer::begin(const Camera3D& cam, const ViewSettings& view, const Lighting& L) {
  view_ = view;
  camPos_ = cam.position;
  drawCalls_ = triangles_ = 0;
  ClearBackground(L.sky);
  BeginMode3D(cam);
  lighting_ = L;
  setLitUniforms(L, true);
  batch_.setLighting(view, L, cam.position);
  terrain_.setLighting(view, L, cam.position);
  cullPlanes(cam, view);
  aimShadows(cam, view, L);
}

void BrickRenderer::aimShadows(const Camera3D& cam, const ViewSettings& view, const Lighting& L) {
  cast_ = Cast::None;
  // Only a light high and bright enough to throw a shadow worth seeing: the sun, or a moon well up and near full.
  // They fade in and out with it rather than switching at sunrise and sunset.
  const float bright = std::max({L.sunCol.x, L.sunCol.y, L.sunCol.z});
  const float sl = std::sqrt(L.sunDir.x * L.sunDir.x + L.sunDir.y * L.sunDir.y + L.sunDir.z * L.sunDir.z);
  auto ramp = [](float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
  };
  const float strength = sl > 0 ? ramp(0.03f, 0.15f, L.sunDir.y / sl) * ramp(0.08f, 0.22f, bright) : 0.0f;
  shadowOn_ = view.shadowRadius > 0 && strength > 0.01f;
  EnableShadows(shadowOn_);
  if (!shadowOn_) return;
  SetShadowStrength(strength);
  shadowR_ = view.shadowRadius;
  shadowD_ = {-L.sunDir.x / sl, -L.sunDir.y / sl, -L.sunDir.z / sl};  // the way the light travels
  if (view.shadowAtTarget) {
    shadowC_ = cam.target;
  } else {
    // Mostly ahead of the camera, where you look, and a little below the eye, where the ground is.
    float fx = cam.target.x - cam.position.x, fz = cam.target.z - cam.position.z;
    const float fl = std::sqrt(fx * fx + fz * fz);
    if (fl > 1e-4f) { fx /= fl; fz /= fl; } else { fx = fz = 0; }
    shadowC_ = {cam.position.x + fx * shadowR_ * 0.45f, cam.position.y - shadowR_ * 0.15f,
                cam.position.z + fz * shadowR_ * 0.45f};
  }
  SetSunLight(shadowD_, WHITE, 1.0f);
  SetShadowBounds(shadowC_, shadowR_);
}

bool BrickRenderer::castsShadow(Vector3 c, float r) const {
  if (!shadowOn_) return false;
  // Foundry's shadow map spans the sphere across the light and from 3 radii on the sun's side of it to its far side.
  const Vector3 v{c.x - shadowC_.x, c.y - shadowC_.y, c.z - shadowC_.z};
  const float along = v.x * shadowD_.x + v.y * shadowD_.y + v.z * shadowD_.z;
  if (along < -3.0f * shadowR_ - r || along > shadowR_ + r) return false;
  const float px = v.x - shadowD_.x * along, py = v.y - shadowD_.y * along, pz = v.z - shadowD_.z * along;
  return px * px + py * py + pz * pz < (shadowR_ + r) * (shadowR_ + r);
}

bool BrickRenderer::shadowReachesView(Vector3 c, float r) const {
  // Its shadow runs down the light from it until it meets the ground, about its height below: longer as the sun sinks.
  const float down = std::max(0.15f, -shadowD_.y);
  const float half = std::min(3.0f * shadowR_, 2.0f * r / down) * 0.5f;
  return inView({c.x + shadowD_.x * half, c.y + shadowD_.y * half, c.z + shadowD_.z * half}, r + half);
}

BrickRenderer::Thing::Thing(BrickRenderer& r, Vector3 lo, Vector3 hi) : r_(r), prev_(r.cast_) {
  const Vector3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
  const float h = 0.5f * std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) + (hi.z - lo.z) * (hi.z - lo.z));
  const bool seen = r.inView(lo, hi);
  decide(seen, r.castsShadow(c, h) && (seen || r.shadowReachesView(c, h)));
}

BrickRenderer::Thing::Thing(BrickRenderer& r, Vector3 c, float radius) : r_(r), prev_(r.cast_) {
  const bool seen = r.inView(c, radius);
  decide(seen, r.castsShadow(c, radius) && (seen || r.shadowReachesView(c, radius)));
}

void BrickRenderer::Thing::decide(bool seen, bool casts) {
  seen_ = seen;
  draw_ = seen || casts;
  r_.cast_ = !casts ? Cast::None : seen ? Cast::Also : Cast::Only;
}

void BrickRenderer::submit(const Mesh& m, const Material& mat, Matrix t) {
  const bool cast = shadowOn_ && cast_ != Cast::None;
  if (cast) {
    SetShadowCasting(true);
    if (cast_ == Cast::Only) SetShadowOnly(true);
  }
  DrawMesh(m, mat, t);
  if (cast) {
    SetShadowCasting(false);
    SetShadowOnly(false);
  }
}

void BrickRenderer::drawSky(const Mesh& m, Matrix t, Color c, const Lighting& L) {
  setLitUniforms(L, false);
  drawMeshAt(m, t, c, 0.0f);
  setLitUniforms(lighting_, true);
}

void BrickRenderer::setLitUniforms(const Lighting& L, bool withFog) {
  auto v3 = [](Vector3 v) { return std::array<float, 3>{v.x, v.y, v.z}; };
  const auto v = v3(camPos_), sun = v3(L.sunDir), sunCol = v3(L.sunCol), fill = v3(L.fillDir),
             fillCol = v3(L.fillCol), sky = v3(L.ambSky), gnd = v3(L.ambGround);
  const float fogC[3] = {L.sky.r / 255.f, L.sky.g / 255.f, L.sky.b / 255.f};
  const float fogStart = view_.viewDistance * 0.35f;
  const float fog[3] = {fogStart, view_.viewDistance - fogStart, withFog ? 1.0f : 0.0f};
  SetShaderValue(lit_, locView_, v.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locLight_, sun.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locLightCol_, sunCol.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locFill_, fill.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locFillCol_, fillCol.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locAmbSky_, sky.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locAmbGround_, gnd.data(), SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locFog_, fogC, SHADER_UNIFORM_VEC3);
  SetShaderValue(lit_, locFogParam_, fog, SHADER_UNIFORM_VEC3);
  const int lamps = (locLampPos_ >= 0 && locLampCol_ >= 0 && locLampDir_ >= 0) ? int(std::min<std::size_t>(L.lamps.size(), 16)) : 0;
  if (lamps > 0) {
    float pos[16 * 4], col[16 * 4], dir[16 * 4];
    for (int i = 0; i < lamps; ++i) {
      const Lamp& l = L.lamps[std::size_t(i)];
      pos[i * 4] = l.pos.x; pos[i * 4 + 1] = l.pos.y; pos[i * 4 + 2] = l.pos.z; pos[i * 4 + 3] = l.reach;
      col[i * 4] = l.color.x; col[i * 4 + 1] = l.color.y; col[i * 4 + 2] = l.color.z; col[i * 4 + 3] = 1;
      dir[i * 4] = 0; dir[i * 4 + 1] = -1; dir[i * 4 + 2] = 0; dir[i * 4 + 3] = -2;  // all directions
    }
    SetShaderValueV(lit_, locLampPos_, pos, SHADER_UNIFORM_VEC4, lamps);
    SetShaderValueV(lit_, locLampCol_, col, SHADER_UNIFORM_VEC4, lamps);
    SetShaderValueV(lit_, locLampDir_, dir, SHADER_UNIFORM_VEC4, lamps);
  }
  SetShaderValue(lit_, locNLamps_, &lamps, SHADER_UNIFORM_INT);
}

void BrickRenderer::cullPlanes(const Camera3D& cam, const ViewSettings& view) {
  // The view volume, for culling: the same projection Foundry uses, but ending at the view distance.
  const float aspect = GetScreenHeight() > 0 ? float(GetScreenWidth()) / float(GetScreenHeight()) : 1.0f;
  const Matrix vp = MatrixMultiply(MatrixLookAt(cam.position, cam.target, cam.up),
                                   MatrixPerspective(cam.fovy * DEG2RAD, aspect, 0.05, std::max(10.0f, view.viewDistance + 20)));
  const float r0[4] = {vp.m0, vp.m4, vp.m8, vp.m12}, r1[4] = {vp.m1, vp.m5, vp.m9, vp.m13},
              r2[4] = {vp.m2, vp.m6, vp.m10, vp.m14}, r3[4] = {vp.m3, vp.m7, vp.m11, vp.m15};
  for (int k = 0; k < 4; ++k) {
    planes_[0][k] = r3[k] + r0[k];
    planes_[1][k] = r3[k] - r0[k];
    planes_[2][k] = r3[k] + r1[k];
    planes_[3][k] = r3[k] - r1[k];
    planes_[4][k] = r3[k] + r2[k];
    planes_[5][k] = r3[k] - r2[k];
  }
  for (auto& p : planes_) {
    const float l = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    if (l > 0)
      for (float& x : p) x /= l;
  }
}

bool BrickRenderer::inView(Vector3 lo, Vector3 hi) const {
  for (const auto& p : planes_) {
    // The box corner furthest along the plane's normal.
    const float x = p[0] >= 0 ? hi.x : lo.x, y = p[1] >= 0 ? hi.y : lo.y, z = p[2] >= 0 ? hi.z : lo.z;
    if (p[0] * x + p[1] * y + p[2] * z + p[3] < 0) return false;
  }
  return true;
}

bool BrickRenderer::inView(Vector3 c, float r) const {
  for (const auto& p : planes_)
    if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] < -r) return false;
  return true;
}

void BrickRenderer::drawWith(LitShader& s, const Mesh& m, Matrix t, Color c, float spec, const Texture2D* tex) {
  if (!s.ok) return drawMeshAt(m, t, c, spec);
  SetShaderValue(s.shader, s.locSpec, &spec, SHADER_UNIFORM_FLOAT);
  s.mat.maps[MATERIAL_MAP_DIFFUSE].color = c;
  s.mat.maps[MATERIAL_MAP_DIFFUSE].texture = tex ? *tex : defaultTex_;
  submit(m, s.mat, t);
  ++drawCalls_;
  triangles_ += std::size_t(m.triangleCount);
}

void BrickRenderer::drawBatch(const Mesh& m, Matrix t, float spec, Color tint) { drawWith(batch_, m, t, tint, spec, nullptr); }

void BrickRenderer::drawTerrain(const Mesh& m, const Texture2D& tiles, float spec, Matrix t) {
  drawWith(terrain_, m, t, WHITE, spec, &tiles);
}

void BrickRenderer::drawMesh(const Mesh& m, Matrix t, Color c, float spec, const Texture2D* tex) {
  if (tex) mat_.maps[MATERIAL_MAP_DIFFUSE].texture = *tex;
  drawMeshAt(m, t, c, spec);
  if (tex) mat_.maps[MATERIAL_MAP_DIFFUSE].texture = defaultTex_;
}

void BrickRenderer::end() { EndMode3D(); }

void BrickRenderer::drawGround(Vector3 focus) {
  const float spec = 0.05f;
  SetShaderValue(lit_, locSpec_, &spec, SHADER_UNIFORM_FLOAT);
  // Follow the camera in whole studs, so the pattern stays put on the grid.
  const float s = float(kStudM);
  const float x = std::floor(focus.x / s) * s, z = std::floor(focus.z / s) * s;
  if (view_.studGrid) {
    groundMat_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    DrawMesh(ground_, groundMat_, MatrixTranslate(x, -0.002f, z));
  } else {
    mat_.maps[MATERIAL_MAP_DIFFUSE].color = Color{92, 140, 80, 255};
    DrawMesh(ground_, mat_, MatrixTranslate(x, -0.002f, z));
  }
  ++drawCalls_;
  triangles_ += 2;
}

Matrix BrickRenderer::partMatrix(PartIndex def, IVec3 pos, Orientation rot) const {
  return partMatrixLocal(def, pos - origin_, rot);
}

Matrix BrickRenderer::partMatrixLocal(PartIndex def, IVec3 pos, Orientation rot) const {
  const PartDef& d = lib_->part(def);
  const float k = float(kTickM);
  const float cx = float(d.bounds.min.x + d.bounds.max.x) * 0.5f * k;
  const float cz = float(d.bounds.min.z + d.bounds.max.z) * 0.5f * k;
  const float by = float(d.bounds.min.y) * k;
  const IVec3 ax = rot.apply({1, 0, 0}), ay = rot.apply({0, 1, 0}), az = rot.apply({0, 0, 1});
  Matrix r = MatrixIdentity();
  r.m0 = float(ax.x); r.m1 = float(ax.y); r.m2 = float(ax.z);
  r.m4 = float(ay.x); r.m5 = float(ay.y); r.m6 = float(ay.z);
  r.m8 = float(az.x); r.m9 = float(az.y); r.m10 = float(az.z);
  const float w = float(kWorldScale);
  Matrix m = MatrixMultiply(MatrixScale(w, w, w), MatrixTranslate(cx, by, cz));
  m = MatrixMultiply(m, r);
  return MatrixMultiply(m, MatrixTranslate(float(pos.x) * k, float(pos.y) * k, float(pos.z) * k));
}

Color BrickRenderer::colorOf(ColorIndex c, MaterialIndex m) const {
  Color out{200, 200, 200, 255};
  if (c < lib_->colorCount()) {
    const ColorDef& cd = lib_->color(c);
    out = {cd.r, cd.g, cd.b, 255};
  }
  if (m < lib_->materialCount()) {
    const MaterialDef& md = lib_->material(m);
    if (!md.paintable) out = {md.r, md.g, md.b, 255};
    out.a = (unsigned char)std::lround(255.0f * md.opacity);
  }
  return out;
}

void BrickRenderer::drawMeshAt(const Mesh& m, Matrix t, Color c, float spec) {
  SetShaderValue(lit_, locSpec_, &spec, SHADER_UNIFORM_FLOAT);
  mat_.maps[MATERIAL_MAP_DIFFUSE].color = c;
  submit(m, mat_, t);
  ++drawCalls_;
  triangles_ += std::size_t(m.triangleCount);
}

void BrickRenderer::drawPart(const PartInstance& p, float alpha, float tint, Color tintColor, int state,
                             const Matrix* frame) {
  if (p.def >= meshes_.size()) return;
  const Matrix t = frame ? MatrixMultiply(partMatrixLocal(p.def, p.pos, p.rot), *frame) : partMatrix(p.def, p.pos, p.rot);
  drawPartAt(p, t, alpha, tint, tintColor, state);
}

void BrickRenderer::drawPartMoved(const PartInstance& p, Matrix extra, const Matrix& frame, int state) {
  if (p.def >= meshes_.size()) return;
  const Matrix t = MatrixMultiply(MatrixMultiply(partMatrixLocal(p.def, p.pos, p.rot), extra), frame);
  drawPartAt(p, t, 1.0f, 0.0f, Color{255, 255, 255, 255}, state);
}

void BrickRenderer::drawPartAt(const PartInstance& p, Matrix t, float alpha, float tint, Color tintColor, int state) {
  const PartMesh& pm = meshes_[p.def];
  const PartDef& d = lib_->part(p.def);
  auto finish = [&](Color c) {
    if (tint > 0) c = mix(c, tintColor, tint);
    c.a = (unsigned char)std::lround(c.a * std::clamp(alpha, 0.0f, 1.0f));
    return c;
  };
  const Color c = finish(colorOf(p.color, p.material));
  const float dx = t.m12 - camPos_.x, dy = t.m13 - camPos_.y, dz = t.m14 - camPos_.z;
  const bool near = dx * dx + dy * dy + dz * dz < view_.detailDistance * view_.detailDistance;
  for (std::size_t i = 0; i < pm.layers.size() && i < d.layers.size(); ++i) {
    const LayerMesh& lm = pm.layers[i];
    const MeshLayer& ld = d.layers[i];
    if (ld.when >= 0 && ld.when != state) continue;
    const Color lc = finish(Color{ld.r, ld.g, ld.b, 255});
    if (lm.hasFar && !near) drawMeshAt(lm.far, t, lc, kAbsSpec);
    else if (lm.hasNear) drawMeshAt(lm.near, t, lc, kAbsSpec);
  }
  if (pm.hasNear && (near || !pm.hasFar)) return drawMeshAt(pm.near, t, c, kAbsSpec);
  if (pm.hasFar) return drawMeshAt(pm.far, t, c, kAbsSpec);
  // No mesh: a box the size of the part.
  const TickBox b = place(d.bounds, p.rot, p.pos - origin_);
  const float k = float(kTickM);
  const IVec3 s = b.size();
  Matrix box = MatrixMultiply(MatrixScale(float(s.x) * k, float(s.y) * k, float(s.z) * k),
                              MatrixTranslate(float(b.min.x + b.max.x) * 0.5f * k, float(b.min.y + b.max.y) * 0.5f * k,
                                              float(b.min.z + b.max.z) * 0.5f * k));
  drawMeshAt(box_, box, c, kAbsSpec);
}

void BrickRenderer::drawScene(const Scene& scene, const std::vector<PartId>& hidden,
                              const std::vector<PartId>& highlight, PartId hover) {
  auto has = [](const std::vector<PartId>& v, PartId id) { return std::binary_search(v.begin(), v.end(), id); };
  const Color select{255, 196, 40, 255}, hoverC{255, 255, 255, 255};
  // Opaque parts first, then see-through ones, so the blend sees what is behind them.
  for (int pass = 0; pass < 2; ++pass) {
    if (pass == 1) rlDisableDepthMask();
    for (const PartInstance& p : scene.parts()) {
      const bool clear = p.material < lib_->materialCount() && lib_->material(p.material).opacity < 0.999f;
      if (clear != (pass == 1) || has(hidden, p.id)) continue;
      // Off screen: not drawn, unless its shadow falls in view.
      if (p.def >= lib_->partCount()) continue;
      const TickBox b = place(lib_->part(p.def).bounds, p.rot, p.pos - origin_);
      const float k = float(kTickM);
      const Thing th(*this, {float(b.min.x) * k, float(b.min.y) * k, float(b.min.z) * k},
                     {float(b.max.x) * k, float(b.max.y) * k, float(b.max.z) * k});
      if (!th) continue;
      if (has(highlight, p.id)) drawPart(p, 1.0f, 0.45f, select);
      else if (p.id == hover) drawPart(p, 1.0f, 0.18f, hoverC);
      else drawPart(p);
    }
    if (pass == 1) rlEnableDepthMask();
  }
}

void BrickRenderer::drawBoxOutline(const TickBox& box, Color c) {
  const TickBox b{box.min - origin_, box.max - origin_};
  const float k = float(kTickM);
  const IVec3 s = b.size();
  DrawCubeWires({float(b.min.x + b.max.x) * 0.5f * k, float(b.min.y + b.max.y) * 0.5f * k,
                 float(b.min.z + b.max.z) * 0.5f * k},
                float(s.x) * k + 0.01f, float(s.y) * k + 0.01f, float(s.z) * k + 0.01f, c);
}

}  // namespace pb
