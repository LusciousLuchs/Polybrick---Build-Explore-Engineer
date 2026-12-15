#include "render/TerrainRenderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

using namespace foundry::compat;

namespace pb {

namespace {

constexpr double kChunkM = world::kChunkCells * world::kCellM;  // 9.6 m
float kDummyVertex[3] = {0, 0, 0};

// Two tiles side by side, light grey (the vertex colour tints them by material):
//   left:  one stud seen from above, a plate surface with a raised stud;
//   right: one plate on the side of a stack, a seam along its top edge and a faint one between studs.
// The terrain shader picks the left tile for faces that face up and the right one for the rest.
Texture2D makeTiles() {
  const int N = 64;
  Image img = GenImageColor(2 * N, N, Color{226, 226, 226, 255});
  ImageDrawRectangle(&img, 0, 0, N, 1, Color{196, 196, 196, 255});
  ImageDrawRectangle(&img, 0, 0, 1, N, Color{196, 196, 196, 255});
  ImageDrawCircle(&img, N / 2 + 2, N / 2 + 2, 19, Color{176, 176, 176, 255});
  ImageDrawCircle(&img, N / 2, N / 2, 19, Color{240, 240, 240, 255});
  ImageDrawCircle(&img, N / 2 - 1, N / 2 - 1, 16, Color{250, 250, 250, 255});
  ImageDrawCircle(&img, N / 2 - 6, N / 2 - 6, 4, Color{255, 255, 255, 255});
  ImageDrawRectangle(&img, N, 0, N, N, Color{214, 214, 214, 255});
  ImageDrawRectangle(&img, N, 0, N, 6, Color{170, 170, 170, 255});      // the seam between plates
  ImageDrawRectangle(&img, N, 6, N, 4, Color{232, 232, 232, 255});      // the plate's top edge catching light
  ImageDrawRectangle(&img, N, 0, 2, N, Color{196, 196, 196, 255});      // between studs
  Texture2D t = LoadTextureFromImage(img);
  UnloadImage(img);
  GenTextureMipmaps(&t);
  SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
  return t;
}

}  // namespace

TerrainRenderer::~TerrainRenderer() { shutdown(); }

void TerrainRenderer::init(const world::Terrain& terrain) {
  shutdown();
  terrain_ = &terrain;
  tiles_ = makeTiles();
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
  fetching_.clear();
  fetched_.clear();
  for (auto& [k, c] : chunks_) freeChunk(c);
  chunks_.clear();
  UnloadTexture(tiles_);
  terrain_ = nullptr;
  ready_ = false;
}

void TerrainRenderer::freeChunk(GpuChunk& c) {
  if (c.has) {
    c.mesh.vertices = nullptr;  // the dummy (see upload)
    UnloadMesh(c.mesh);
  }
  c.has = false;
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
    if (job.lod < 0) {
      terrain_->chunk(job.cx, job.cz);  // into the terrain's cache
      std::lock_guard<std::mutex> l(mu_);
      fetched_.push_back(world::chunkKey(job.cx, job.cz));
      --busy_;
      continue;
    }
    world::ChunkMesh m;
    world::meshChunk(*terrain_, job.cx, job.cz, job.lod, job.edits, m, job.snowYear);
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
  c.snowYear = m.snowYear;
  c.climate = m.climate;
  world::MeshArrays& a = m.mesh;
  if (!a.empty()) {
    Mesh g{};
    g.vertexCount = int(a.pos.size() / 3);
    g.triangleCount = g.vertexCount / 3;
    g.vertices = a.pos.data();
    g.normals = a.nrm.data();
    g.texcoords = a.uv.data();
    g.colors = a.col.data();
    UploadMesh(&g, false);
    // The GPU has it now. DrawMesh only checks that vertices is set, so point it at a dummy and let the arrays go.
    g.vertices = kDummyVertex;
    g.normals = nullptr;
    g.texcoords = nullptr;
    g.colors = nullptr;
    c.mesh = g;
    c.has = true;
  }
  const std::uint64_t key = world::chunkKey(m.cx, m.cz);
  auto it = chunks_.find(key);
  if (it != chunks_.end()) freeChunk(it->second);
  chunks_[key] = std::move(c);
}

void TerrainRenderer::update(DVec3 cam, float distance, float columnsDistance) {
  if (!ready_) return;
  {
    std::lock_guard<std::mutex> l(mu_);
    for (std::uint64_t key : fetched_) fetching_.erase(key);
    fetched_.clear();
  }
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
    if (s != scheduled_.end() && s->second == std::make_tuple(m.lod, m.version, m.snowYear)) scheduled_.erase(s);
    upload(m);
    if (std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(4)) break;
  }

  // What should exist: every chunk within the distance, at the detail its distance calls for.
  const std::int64_t ccx = std::int64_t(std::floor(cam.x / kChunkM)), ccz = std::int64_t(std::floor(cam.z / kChunkM));
  const int R = int(std::ceil(distance / kChunkM)) + 1;
  // Look for missing columns a few times a second, or when the camera reaches another chunk.
  const bool fetch = columnsDistance > 0 && (++fetchClock_ >= 8 || ccx != fetchCx_ || ccz != fetchCz_);
  if (fetch) {
    fetchClock_ = 0;
    fetchCx_ = ccx;
    fetchCz_ = ccz;
  }
  std::vector<Job> want;
  for (std::int64_t dz = -R; dz <= R; ++dz)
    for (std::int64_t dx = -R; dx <= R; ++dx) {
      const std::int64_t cx = ccx + dx, cz = ccz + dz;
      const double mx = (double(cx) + 0.5) * kChunkM - cam.x, mz = (double(cz) + 0.5) * kChunkM - cam.z;
      const float d = float(std::sqrt(mx * mx + mz * mz));
      if (d > distance + float(kChunkM)) continue;
      const int lod = lodFor(d);
      const std::uint32_t ver = terrain_->chunkVersion(cx, cz);
      const std::uint64_t key = world::chunkKey(cx, cz);
      // Columns for the far chunks within reach (near ones get theirs from meshing), after the meshes about there.
      if (fetch && lod > 0 && d <= columnsDistance && !fetching_.count(key) && !terrain_->cachedChunk(cx, cz))
        want.push_back({cx, cz, -1, 0, d + 60.0f, {}, -1});
      auto have = chunks_.find(key);
      bool snowOnly = false;
      if (have != chunks_.end() && have->second.lod == lod && have->second.version == ver) {
        GpuChunk& g = have->second;
        if (g.snowYear == snowYear_) continue;
        // A new day: only chunks where the snow could have come or gone are built again.
        if (g.climate.sameSnow(g.snowYear, snowYear_)) {
          g.snowYear = snowYear_;
          continue;
        }
        snowOnly = true;
      }
      auto sch = scheduled_.find(key);
      if (sch != scheduled_.end() && sch->second == std::make_tuple(lod, ver, snowYear_)) continue;
      // Missing chunks first, then edited ones, then the day's snow, then detail changes.
      const float pri = d + (have == chunks_.end() ? 0.0f
                             : have->second.version != ver ? 20.0f
                             : snowOnly                    ? 250.0f
                                                           : 400.0f);
      want.push_back({cx, cz, lod, ver, pri, {}, snowYear_});
    }
  if (!want.empty()) {
    std::sort(want.begin(), want.end(), [](const Job& a, const Job& b) { return a.priority < b.priority; });
    std::lock_guard<std::mutex> l(mu_);
    // Don't flood the queue: it's re-planned every frame anyway.
    const std::size_t room = jobs_.size() < 48 ? 48 - jobs_.size() : 0;
    for (std::size_t i = 0; i < want.size() && i < room; ++i) {
      Job& j = want[i];
      if (j.lod < 0) {
        fetching_.insert(world::chunkKey(j.cx, j.cz));
        jobs_.push_back(std::move(j));
        continue;
      }
      if (j.lod == 0) j.edits = world::snapshotEdits(*terrain_, j.cx, j.cz);
      scheduled_[world::chunkKey(j.cx, j.cz)] = {j.lod, j.version, j.snowYear};
      jobs_.push_back(std::move(j));
    }
  }
  cv_.notify_all();

  // Forget chunks well out of range.
  const double drop = distance + 3 * kChunkM;
  for (auto it = chunks_.begin(); it != chunks_.end();) {
    const std::int64_t cx = std::int32_t(std::uint32_t(it->first >> 32)), cz = std::int32_t(std::uint32_t(it->first));
    const double mx = (double(cx) + 0.5) * kChunkM - cam.x, mz = (double(cz) + 0.5) * kChunkM - cam.z;
    if (mx * mx + mz * mz > drop * drop) {
      freeChunk(it->second);
      it = chunks_.erase(it);
    } else {
      ++it;
    }
  }
}

bool TerrainRenderer::readyAround(DVec3 p, int r) const {
  const std::int64_t ccx = std::int64_t(std::floor(p.x / kChunkM)), ccz = std::int64_t(std::floor(p.z / kChunkM));
  for (std::int64_t dz = -r; dz <= r; ++dz)
    for (std::int64_t dx = -r; dx <= r; ++dx)
      if (!chunks_.count(world::chunkKey(ccx + dx, ccz + dz))) return false;
  return true;
}

void TerrainRenderer::draw(BrickRenderer& r, DVec3 cam, Vector3, float distance) {
  lastTriangles_ = 0;
  lastDrawn_ = 0;
  const DVec3 o = r.originM();
  for (auto& [key, c] : chunks_) {
    if (!c.has) continue;
    const std::int64_t cx = std::int32_t(std::uint32_t(key >> 32)), cz = std::int32_t(std::uint32_t(key));
    const double mx = (double(cx) + 0.5) * kChunkM - cam.x, mz = (double(cz) + 0.5) * kChunkM - cam.z;
    const double d2 = mx * mx + mz * mz;
    if (d2 > (distance + kChunkM) * (distance + kChunkM)) continue;
    // Only chunks the camera can see (their box, from the lowest to the highest face), or whose hills shade what it sees.
    const float x0 = float(double(cx) * kChunkM - o.x), z0 = float(double(cz) * kChunkM - o.z);
    const BrickRenderer::Thing th(r, {x0, c.minY, z0}, {x0 + float(kChunkM), c.maxY, z0 + float(kChunkM)});
    if (!th) continue;
    r.drawTerrain(c.mesh, tiles_, 0.05f, MatrixTranslate(x0, 0, z0));
    if (!th.seen()) continue;
    lastTriangles_ += std::size_t(c.mesh.triangleCount);
    ++lastDrawn_;
  }
}

}  // namespace pb
