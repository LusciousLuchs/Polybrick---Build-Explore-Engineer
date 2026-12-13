#include "render/TerrainRenderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

using namespace foundry::compat;

namespace pb {

namespace {

constexpr float kChunkM = float(world::kChunkCells * world::kCellM);  // 9.6 m
float kDummyVertex[3] = {0, 0, 0};

// One stud, seen from above: plate surface with a raised stud. Light grey, tinted by the material.
Texture2D makeTopTexture() {
  const int N = 64;
  Image img = GenImageColor(N, N, Color{226, 226, 226, 255});
  ImageDrawRectangle(&img, 0, 0, N, 1, Color{196, 196, 196, 255});
  ImageDrawRectangle(&img, 0, 0, 1, N, Color{196, 196, 196, 255});
  ImageDrawCircle(&img, N / 2 + 2, N / 2 + 2, 19, Color{176, 176, 176, 255});
  ImageDrawCircle(&img, N / 2, N / 2, 19, Color{240, 240, 240, 255});
  ImageDrawCircle(&img, N / 2 - 1, N / 2 - 1, 16, Color{250, 250, 250, 255});
  ImageDrawCircle(&img, N / 2 - 6, N / 2 - 6, 4, Color{255, 255, 255, 255});
  Texture2D t = LoadTextureFromImage(img);
  UnloadImage(img);
  GenTextureMipmaps(&t);
  SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
  return t;
}

// One plate on the side of a stack: a seam along the top edge and a faint one between studs.
Texture2D makeSideTexture() {
  const int N = 64;
  Image img = GenImageColor(N, N, Color{214, 214, 214, 255});
  ImageDrawRectangle(&img, 0, 0, N, 6, Color{170, 170, 170, 255});      // the seam between plates
  ImageDrawRectangle(&img, 0, 6, N, 4, Color{232, 232, 232, 255});      // the plate's top edge catching light
  ImageDrawRectangle(&img, 0, 0, 2, N, Color{196, 196, 196, 255});      // between studs
  Texture2D t = LoadTextureFromImage(img);
  UnloadImage(img);
  GenTextureMipmaps(&t);
  SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
  return t;
}

Mesh makeWaterMesh() {
  const float S = 1.0f;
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
  }
  UploadMesh(&m, false);
  return m;
}

}  // namespace

TerrainRenderer::~TerrainRenderer() { shutdown(); }

void TerrainRenderer::init(const world::Terrain& terrain) {
  shutdown();
  terrain_ = &terrain;
  topTex_ = makeTopTexture();
  sideTex_ = makeSideTexture();
  water_ = makeWaterMesh();
  stop_ = false;
  const unsigned hw = std::max(2u, std::thread::hardware_concurrency());
  const unsigned n = std::clamp(hw - 1, 1u, 6u);
  for (unsigned i = 0; i < n; ++i) threads_.emplace_back([this] { worker(); });
  ready_ = true;
}

void TerrainRenderer::shutdown() {
  if (!ready_) return;
  {
    std::lock_guard<std::mutex> l(mu_);
    stop_ = true;
    jobs_.clear();
  }
  cv_.notify_all();
  for (std::thread& t : threads_) t.join();
  threads_.clear();
  done_.clear();
  scheduled_.clear();
  for (auto& [k, c] : chunks_) freeChunk(c);
  chunks_.clear();
  UnloadTexture(topTex_);
  UnloadTexture(sideTex_);
  UnloadMesh(water_);
  terrain_ = nullptr;
  ready_ = false;
}

void TerrainRenderer::freeChunk(GpuChunk& c) {
  for (GpuMesh& g : c.meshes) {
    g.mesh.vertices = nullptr;  // the dummy (see upload)
    UnloadMesh(g.mesh);
  }
  c.meshes.clear();
}

std::size_t TerrainRenderer::pending() const {
  std::lock_guard<std::mutex> l(mu_);
  return jobs_.size() + done_.size() + std::size_t(busy_.load());
}

int TerrainRenderer::lodFor(float d) const {
  if (d < 80) return 0;
  if (d < 170) return 1;
  return 2;
}

void TerrainRenderer::worker() {
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> l(mu_);
      cv_.wait(l, [this] { return stop_ || !jobs_.empty(); });
      if (stop_) return;
      // Nearest first.
      auto it = std::min_element(jobs_.begin(), jobs_.end(), [](const Job& a, const Job& b) { return a.priority < b.priority; });
      job = std::move(*it);
      *it = std::move(jobs_.back());
      jobs_.pop_back();
      ++busy_;
    }
    world::ChunkMesh m;
    world::meshChunk(*terrain_, job.cx, job.cz, job.lod, job.edits, m);
    m.version = job.version;
    {
      std::lock_guard<std::mutex> l(mu_);
      done_.push_back(std::move(m));
      --busy_;
    }
  }
}

void TerrainRenderer::upload(world::ChunkMesh& m) {
  GpuChunk c;
  c.lod = m.lod;
  c.version = m.version;
  c.minY = m.minY;
  c.maxY = m.maxY;
  auto add = [&](world::MeshArrays& a, int mat, bool top) {
    if (a.empty()) return;
    Mesh g{};
    g.vertexCount = int(a.pos.size() / 3);
    g.triangleCount = g.vertexCount / 3;
    g.vertices = a.pos.data();
    g.normals = a.nrm.data();
    g.texcoords = a.uv.data();
    UploadMesh(&g, false);
    // The GPU has it now. DrawMesh only checks that vertices is set, so point it at a dummy and let the arrays go.
    g.vertices = kDummyVertex;
    g.normals = nullptr;
    g.texcoords = nullptr;
    c.meshes.push_back({g, mat, top});
  };
  for (int i = 0; i < world::kMatCount; ++i) {
    add(m.top[std::size_t(i)], i, true);
    add(m.side[std::size_t(i)], i, false);
  }
  const std::uint64_t key = world::chunkKey(m.cx, m.cz);
  auto it = chunks_.find(key);
  if (it != chunks_.end()) freeChunk(it->second);
  chunks_[key] = std::move(c);
}

void TerrainRenderer::update(Vector3 cam, float distance) {
  if (!ready_) return;
  // Upload what's finished, within a small time budget.
  const auto t0 = std::chrono::steady_clock::now();
  for (int n = 0; n < 64; ++n) {
    world::ChunkMesh m;
    {
      std::lock_guard<std::mutex> l(mu_);
      if (done_.empty()) break;
      m = std::move(done_.front());
      done_.pop_front();
    }
    const std::uint64_t key = world::chunkKey(m.cx, m.cz);
    auto s = scheduled_.find(key);
    if (s != scheduled_.end() && s->second == std::make_pair(m.lod, m.version)) scheduled_.erase(s);
    upload(m);
    if (std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(4)) break;
  }

  // What should exist: every chunk within the distance, at the detail its distance calls for.
  const std::int64_t ccx = std::int64_t(std::floor(cam.x / kChunkM)), ccz = std::int64_t(std::floor(cam.z / kChunkM));
  const int R = int(std::ceil(distance / kChunkM)) + 1;
  std::vector<Job> want;
  for (std::int64_t dz = -R; dz <= R; ++dz)
    for (std::int64_t dx = -R; dx <= R; ++dx) {
      const std::int64_t cx = ccx + dx, cz = ccz + dz;
      const float mx = (float(cx) + 0.5f) * kChunkM - cam.x, mz = (float(cz) + 0.5f) * kChunkM - cam.z;
      const float d = std::sqrt(mx * mx + mz * mz);
      if (d > distance + kChunkM) continue;
      const int lod = lodFor(d);
      const std::uint32_t ver = terrain_->chunkVersion(cx, cz);
      const std::uint64_t key = world::chunkKey(cx, cz);
      auto have = chunks_.find(key);
      if (have != chunks_.end() && have->second.lod == lod && have->second.version == ver) continue;
      auto sch = scheduled_.find(key);
      if (sch != scheduled_.end() && sch->second == std::make_pair(lod, ver)) continue;
      // Missing chunks first, then edited ones, then detail changes.
      const float pri = d + (have == chunks_.end() ? 0.0f : (have->second.version != ver ? 20.0f : 400.0f));
      want.push_back({cx, cz, lod, ver, pri, {}});
    }
  if (!want.empty()) {
    std::sort(want.begin(), want.end(), [](const Job& a, const Job& b) { return a.priority < b.priority; });
    std::lock_guard<std::mutex> l(mu_);
    // Don't flood the queue: it's re-planned every frame anyway.
    const std::size_t room = jobs_.size() < 48 ? 48 - jobs_.size() : 0;
    for (std::size_t i = 0; i < want.size() && i < room; ++i) {
      Job& j = want[i];
      if (j.lod == 0) j.edits = world::snapshotEdits(*terrain_, j.cx, j.cz);
      scheduled_[world::chunkKey(j.cx, j.cz)] = {j.lod, j.version};
      jobs_.push_back(std::move(j));
    }
  }
  cv_.notify_all();

  // Forget chunks well out of range.
  const float drop = distance + 3 * kChunkM;
  for (auto it = chunks_.begin(); it != chunks_.end();) {
    const std::int64_t cx = std::int32_t(std::uint32_t(it->first >> 32)), cz = std::int32_t(std::uint32_t(it->first));
    const float mx = (float(cx) + 0.5f) * kChunkM - cam.x, mz = (float(cz) + 0.5f) * kChunkM - cam.z;
    if (mx * mx + mz * mz > drop * drop) {
      freeChunk(it->second);
      it = chunks_.erase(it);
    } else {
      ++it;
    }
  }
}

bool TerrainRenderer::readyAround(Vector3 p, int r) const {
  const std::int64_t ccx = std::int64_t(std::floor(p.x / kChunkM)), ccz = std::int64_t(std::floor(p.z / kChunkM));
  for (std::int64_t dz = -r; dz <= r; ++dz)
    for (std::int64_t dx = -r; dx <= r; ++dx)
      if (!chunks_.count(world::chunkKey(ccx + dx, ccz + dz))) return false;
  return true;
}

void TerrainRenderer::draw(BrickRenderer& r, Vector3 cam, Vector3 fwd, float distance) {
  lastTriangles_ = 0;
  const float flen = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
  const float fx = flen > 1e-4f ? fwd.x / flen : 0, fz = flen > 1e-4f ? fwd.z / flen : 0;
  const float half = kChunkM * 0.75f;
  for (auto& [key, c] : chunks_) {
    const std::int64_t cx = std::int32_t(std::uint32_t(key >> 32)), cz = std::int32_t(std::uint32_t(key));
    const float mx = (float(cx) + 0.5f) * kChunkM - cam.x, mz = (float(cz) + 0.5f) * kChunkM - cam.z;
    const float d2 = mx * mx + mz * mz;
    if (d2 > (distance + kChunkM) * (distance + kChunkM)) continue;
    // Behind the camera (allowing for the chunk's size and looking steeply down).
    if (d2 > 4 * kChunkM * kChunkM && mx * fx + mz * fz < -half && std::abs(fwd.y) < 0.85f) continue;
    for (const GpuMesh& g : c.meshes) {
      const world::MatInfo& mi = world::matInfo(world::Mat(g.mat));
      r.drawMesh(g.mesh, MatrixIdentity(), Color{mi.r, mi.g, mi.b, 255}, 0.05f, g.top ? &topTex_ : &sideTex_);
      lastTriangles_ += std::size_t(g.mesh.triangleCount);
    }
  }
}

void TerrainRenderer::drawWater(BrickRenderer& r, Vector3 cam, float distance, Color tint) {
  // One sheet at sea level, following the camera; land above it hides it.
  const float s = distance + kChunkM;
  const Matrix t = MatrixMultiply(MatrixScale(s, 1, s), MatrixTranslate(cam.x, -0.03f, cam.z));
  r.drawMesh(water_, t, tint, 0.9f);
}

}  // namespace pb
