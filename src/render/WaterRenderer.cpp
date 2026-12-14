#include "render/WaterRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "render/PbShaders.hpp"
#include "world/Noise.hpp"

using namespace foundry::compat;

namespace pb {

namespace {

constexpr int kNoiseSize = 128;
constexpr float kFoamScaleA = 0.21f, kFoamScaleB = 0.53f;  // texture repeats per metre (as in the shader)
constexpr double kFlowCycle = 3.0;                          // seconds per cycle of the ripples' downstream drift
constexpr float kFadeNear = 36.0f, kFadeFar = 46.0f;        // where the surface stops moving up and down (metres)

// Value noise that wraps round every `period` texels, so the texture tiles.
double tiledNoise(std::uint64_t seed, int x, int y, int period) {
  const double fx = double(x) * period / kNoiseSize, fy = double(y) * period / kNoiseSize;
  const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
  const double tx = noise::fade(fx - x0), ty = noise::fade(fy - y0);
  auto v = [&](int i, int j) {
    return noise::unit(noise::hash(seed, std::uint64_t(period), ((i % period) + period) % period, ((j % period) + period) % period));
  };
  const double a = v(x0, y0) + (v(x0 + 1, y0) - v(x0, y0)) * tx;
  const double b = v(x0, y0 + 1) + (v(x0 + 1, y0 + 1) - v(x0, y0 + 1)) * tx;
  return a + (b - a) * ty;
}

// Red: foam-like veins (ridged noise); green: soft blotches.
Texture2D makeNoise() {
  Image img = GenImageColor(kNoiseSize, kNoiseSize, WHITE);
  auto* px = static_cast<Color*>(img.data);
  for (int y = 0; y < kNoiseSize; ++y)
    for (int x = 0; x < kNoiseSize; ++x) {
      double r = 0, g = 0, w = 0;
      for (int o = 0; o < 3; ++o) {
        const int p = 8 << o;
        const double a = 1.0 / double(1 << o);
        r += (1 - std::abs(2 * tiledNoise(11, x, y, p) - 1)) * a;
        g += tiledNoise(23, x, y, p) * a;
        w += a;
      }
      r /= w;
      g /= w;
      px[y * kNoiseSize + x] = Color{(unsigned char)std::lround(std::clamp(r * r * 1.15, 0.0, 1.0) * 255),
                                     (unsigned char)std::lround(g * 255), 128, 255};
    }
  Texture2D t = LoadTextureFromImage(img);
  UnloadImage(img);
  GenTextureMipmaps(&t);
  SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
  return t;
}

double fract(double v) { return v - std::floor(v); }

Vector3 lerp3(Vector3 a, Vector3 b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }

}  // namespace

bool WaterRenderer::init(const world::Terrain& terrain, std::uint64_t seed) {
  shutdown();
  waves_ = world::Waves(seed);
  surface_ = std::make_unique<world::WaterSurface>(terrain);
  shader_ = LoadShaderFromMemory(kPb_water_vs, kPb_water_fs);
  if (!IsShaderReady(shader_)) return false;
  shader_.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(shader_, "matModel");
  auto loc = [&](const char* name) {
    int l = GetShaderLocation(shader_, name);
    if (l < 0) l = GetShaderLocation(shader_, (std::string(name) + "[0]").c_str());
    return l;
  };
  locView_ = loc("viewPos");
  locLight_ = loc("lightDir");
  locLightCol_ = loc("lightCol");
  locAmbSky_ = loc("ambSky");
  locAmbGround_ = loc("ambGround");
  locFog_ = loc("fogColor");
  locFogParam_ = loc("fogParam");
  locWaves_ = loc("waves");
  locRipples_ = loc("ripples");
  locFlowTime_ = loc("flowTime");
  locFoamShift_ = loc("foamShift");
  locDeep_ = loc("deepCol");
  locShallow_ = loc("shallowCol");
  locSkyTop_ = loc("skyTop");
  locFoamCol_ = loc("foamCol");
  locWaveFade_ = loc("waveFade");
  noise_ = makeNoise();
  mat_ = LoadMaterialDefault();
  mat_.shader = shader_;
  mat_.maps[MATERIAL_MAP_DIFFUSE].texture = noise_;
  mat_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
  built_ = false;
  ready_ = true;
  return true;
}

void WaterRenderer::shutdown() {
  for (int l = 0; l < world::WaterSurface::kLevels; ++l)
    if (has_[std::size_t(l)]) {
      UnloadMesh(meshes_[std::size_t(l)]);
      meshes_[std::size_t(l)] = Mesh{};
      has_[std::size_t(l)] = false;
    }
  if (!ready_) return;
  UnloadTexture(noise_);
  UnloadMaterial(mat_);
  UnloadShader(shader_);
  surface_.reset();
  ready_ = false;
}

void WaterRenderer::rebuild(int level) {
  const std::size_t l = std::size_t(level);
  if (has_[l]) {
    UnloadMesh(meshes_[l]);
    meshes_[l] = Mesh{};
    has_[l] = false;
  }
  sinceBuild_[l] = 0;
  std::vector<float> pos;
  std::vector<std::uint8_t> rgba;
  std::vector<float> shore;
  surface_->build(level, ai_, aj_, pos, rgba, shore);
  if (pos.empty()) return;
  Mesh m{};
  m.vertexCount = int(pos.size() / 3);
  m.triangleCount = m.vertexCount / 3;
  m.vertices = static_cast<float*>(MemAlloc(unsigned(pos.size() * sizeof(float))));
  m.colors = static_cast<unsigned char*>(MemAlloc(unsigned(rgba.size())));
  std::memcpy(m.vertices, pos.data(), pos.size() * sizeof(float));
  std::memcpy(m.colors, rgba.data(), rgba.size());
  m.texcoords = static_cast<float*>(MemAlloc(unsigned(shore.size() * sizeof(float))));
  std::memcpy(m.texcoords, shore.data(), shore.size() * sizeof(float));
  UploadMesh(&m, false);
  meshes_[l] = m;
  has_[l] = true;
}

void WaterRenderer::update(DVec3 cam, float distance, double dt, bool loading) {
  if (!ready_) return;
  const double reach = double(distance) + 2 * world::kChunkCells * world::kCellM;
  surface_->update(cam.x, cam.z, reach, loading ? 400 : 48);
  std::int64_t ai = 0, aj = 0;
  world::WaterSurface::anchorFor(cam.x, cam.z, ai, aj);
  const int levels = world::WaterSurface::levelsFor(double(distance) + world::kChunkCells * world::kCellM);
  if (!built_ || ai != ai_ || aj != aj_ || levels != levels_) {
    ai_ = ai;
    aj_ = aj;
    levels_ = levels;
    built_ = true;
    for (int l = 0; l < world::WaterSurface::kLevels; ++l) {
      surface_->takeChanged(l);
      if (l < levels_) rebuild(l);
      else if (has_[std::size_t(l)]) {
        UnloadMesh(meshes_[std::size_t(l)]);
        meshes_[std::size_t(l)] = Mesh{};
        has_[std::size_t(l)] = false;
      }
    }
    return;
  }
  // Changed ground: rebuild a ring now and then rather than every frame (the middle square more often).
  for (int l = 0; l < levels_; ++l) {
    sinceBuild_[std::size_t(l)] += dt;
    const double wait = l == 0 ? 0.15 : 0.5;
    if (sinceBuild_[std::size_t(l)] >= wait && surface_->takeChanged(l)) rebuild(l);
  }
}

void WaterRenderer::draw(BrickRenderer& r, const Lighting& L, double worldTime, float warmth) {
  if (!ready_ || !built_) return;
  const DVec3 o = r.originM();
  const double t = worldTime;
  // The swell and ripples, phased for the render origin (see world/Waves.hpp).
  const double sea = waves_.seaState(t);
  float wv[world::Waves::kTrains * 4], rp[world::Waves::kRipples * 4];
  for (int i = 0; i < world::Waves::kTrains; ++i) {
    const world::WaveTrain& w = waves_.trains()[std::size_t(i)];
    wv[i * 4] = w.k * w.dirX;
    wv[i * 4 + 1] = w.k * w.dirZ;
    wv[i * 4 + 2] = float(double(w.amp) * sea);
    wv[i * 4 + 3] = waves_.phaseAt(i, o.x, o.z, t);
  }
  for (int i = 0; i < world::Waves::kRipples; ++i) {
    const world::WaveTrain& w = waves_.ripples()[std::size_t(i)];
    rp[i * 4] = w.k * w.dirX;
    rp[i * 4 + 1] = w.k * w.dirZ;
    rp[i * 4 + 2] = float(double(w.amp) * (0.7 + 0.3 * sea));
    rp[i * 4 + 3] = waves_.ripplePhaseAt(i, o.x, o.z, t);
  }
  const float flowTime[2] = {float(fract(t / kFlowCycle)), float(kFlowCycle)};
  // The foam texture drifts downwind; worked out from the world position so moving the origin doesn't shift it.
  const double wx = waves_.windX(), wz = waves_.windZ();
  const float foamShift[4] = {float(fract(o.x * kFoamScaleA + wx * t * 0.012)), float(fract(o.z * kFoamScaleA + wz * t * 0.012)),
                              float(fract(o.x * kFoamScaleB - wz * t * 0.02 + 0.37)), float(fract(o.z * kFoamScaleB + wx * t * 0.02 + 0.11))};
  const Vector3 cam = r.cameraPosition();
  const float view[3] = {cam.x, cam.y, cam.z};
  const float sun[3] = {L.sunDir.x, L.sunDir.y, L.sunDir.z}, sunCol[3] = {L.sunCol.x, L.sunCol.y, L.sunCol.z};
  const float ambS[3] = {L.ambSky.x, L.ambSky.y, L.ambSky.z}, ambG[3] = {L.ambGround.x, L.ambGround.y, L.ambGround.z};
  const float fogC[3] = {L.sky.r / 255.f, L.sky.g / 255.f, L.sky.b / 255.f};
  const float vd = r.view().viewDistance, fogStart = vd * 0.35f;
  const float fog[3] = {fogStart, vd - fogStart, 1.0f};
  const float wf = std::clamp(warmth, 0.0f, 1.0f);
  const Vector3 deep = lerp3({0.035f, 0.15f, 0.21f}, {0.02f, 0.22f, 0.32f}, wf);
  const Vector3 shallow = lerp3({0.17f, 0.36f, 0.37f}, {0.10f, 0.62f, 0.58f}, wf);
  const float deepC[3] = {deep.x, deep.y, deep.z}, shallowC[3] = {shallow.x, shallow.y, shallow.z};
  const float skyTop[3] = {fogC[0] * 0.62f, fogC[1] * 0.76f, std::min(1.0f, fogC[2] * 0.98f)};
  const float foamC[3] = {0.95f, 0.97f, 1.0f};
  const float fade[2] = {kFadeNear, kFadeFar};
  SetShaderValue(shader_, locView_, view, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locLight_, sun, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locLightCol_, sunCol, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locAmbSky_, ambS, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locAmbGround_, ambG, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locFog_, fogC, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locFogParam_, fog, SHADER_UNIFORM_VEC3);
  SetShaderValueV(shader_, locWaves_, wv, SHADER_UNIFORM_VEC4, world::Waves::kTrains);
  SetShaderValueV(shader_, locRipples_, rp, SHADER_UNIFORM_VEC4, world::Waves::kRipples);
  SetShaderValue(shader_, locFlowTime_, flowTime, SHADER_UNIFORM_VEC2);
  SetShaderValue(shader_, locFoamShift_, foamShift, SHADER_UNIFORM_VEC4);
  SetShaderValue(shader_, locDeep_, deepC, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locShallow_, shallowC, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locSkyTop_, skyTop, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locFoamCol_, foamC, SHADER_UNIFORM_VEC3);
  SetShaderValue(shader_, locWaveFade_, fade, SHADER_UNIFORM_VEC2);
  // Just under sea level, so the top of the beach (y = 0) hides the still water's edge.
  const float x = float(double(ai_) * world::WaterSurface::kStepM - o.x), z = float(double(aj_) * world::WaterSurface::kStepM - o.z);
  const Matrix m = MatrixTranslate(x, -0.03f, z);
  for (int l = 0; l < levels_; ++l) {
    if (!has_[std::size_t(l)]) continue;
    DrawMesh(meshes_[std::size_t(l)], mat_, m);
    r.countDraw(std::size_t(meshes_[std::size_t(l)].triangleCount));
  }
}

}  // namespace pb
