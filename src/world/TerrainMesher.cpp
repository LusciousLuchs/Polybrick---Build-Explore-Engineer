#include "world/TerrainMesher.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <map>

#include "world/Climate.hpp"

namespace pb::world {

namespace {

constexpr std::int32_t kBottom = -100000;  // "solid all the way down"

// A column's solid cells as intervals [lo, hi), lowest first, and its materials.
struct ColumnRuns {
  Column col;
  std::array<std::pair<std::int32_t, std::int32_t>, 8> runs{};
  int n = 0;
  const std::vector<std::pair<std::int32_t, Mat>>* edits = nullptr;
  std::vector<std::pair<std::int32_t, Mat>> own;  // the edits plus today's ice, when the water is frozen

  Mat mat(std::int32_t y) const {
    if (edits)
      for (auto& [ey, m] : *edits)
        if (ey == y) return m;
    return col.materialAt(y);
  }
  std::int32_t top() const { return n ? runs[std::size_t(n - 1)].second : kBottom; }
};

void buildRuns(ColumnRuns& c) {
  c.n = 1;
  c.runs[0] = {kBottom, c.col.height};
  if (!c.edits || c.edits->empty()) return;
  // Apply the edits in height order: carve out air, add solid cells, then merge neighbours.
  std::vector<std::pair<std::int32_t, Mat>> e(*c.edits);
  std::sort(e.begin(), e.end(), [](auto& a, auto& b) { return a.first < b.first; });
  std::vector<std::pair<std::int32_t, std::int32_t>> r{{kBottom, c.col.height}};
  for (auto& [y, m] : e) {
    std::vector<std::pair<std::int32_t, std::int32_t>> next;
    bool inside = false;
    for (auto& iv : r) {
      if (y >= iv.first && y < iv.second) {
        inside = true;
        if (m == Mat::Air) {
          if (iv.first < y) next.push_back({iv.first, y});
          if (y + 1 < iv.second) next.push_back({y + 1, iv.second});
          continue;
        }
      }
      next.push_back(iv);
    }
    if (!inside && m != Mat::Air) next.push_back({y, y + 1});
    std::sort(next.begin(), next.end());
    r.clear();
    for (auto& iv : next) {
      if (!r.empty() && r.back().second >= iv.first) r.back().second = std::max(r.back().second, iv.second);
      else r.push_back(iv);
    }
  }
  // Keep the topmost few (anything deeper is buried out of sight).
  const std::size_t keep = std::min<std::size_t>(r.size(), c.runs.size());
  c.n = int(keep);
  for (std::size_t i = 0; i < keep; ++i) c.runs[i] = r[r.size() - keep + i];
}

// A side wall to emit: on the face of block columns facing `dir`, from plate y0 to y1, along [t0, t1) cells.
struct Wall {
  int dir;
  double plane;
  std::int32_t y0, y1;
  Mat mat;
  double t0, t1;
};

struct Builder {
  ChunkMesh& out;
  double ox = 0, oz = 0;  // the chunk's corner, in cells: vertices are made relative to it
  float minY = 1e9f, maxY = -1e9f;
  std::uint8_t rgba[4] = {255, 255, 255, 255};
  std::vector<Wall> walls;

  void colour(Mat m) {
    const MatInfo& mi = matInfo(m);
    rgba[0] = mi.r;
    rgba[1] = mi.g;
    rgba[2] = mi.b;
  }

  // A quad with corners in order around its edge; flipped if needed so it faces along `n`.
  void quad(MeshArrays& m, const float (&p)[4][3], const float (&t)[4][2], const float (&n)[3]) {
    const float ax = p[1][0] - p[0][0], ay = p[1][1] - p[0][1], az = p[1][2] - p[0][2];
    const float bx = p[2][0] - p[0][0], by = p[2][1] - p[0][1], bz = p[2][2] - p[0][2];
    const float cx = ay * bz - az * by, cy = az * bx - ax * bz, cz = ax * by - ay * bx;
    const bool flip = cx * n[0] + cy * n[1] + cz * n[2] < 0;
    static const int kOrder[2][6] = {{0, 1, 2, 0, 2, 3}, {0, 2, 1, 0, 3, 2}};
    for (int i : kOrder[flip ? 1 : 0]) {
      m.pos.insert(m.pos.end(), {p[i][0], p[i][1], p[i][2]});
      m.nrm.insert(m.nrm.end(), {n[0], n[1], n[2]});
      m.uv.insert(m.uv.end(), {t[i][0], t[i][1]});
      m.col.insert(m.col.end(), {rgba[0], rgba[1], rgba[2], rgba[3]});
      minY = std::min(minY, p[i][1]);
      maxY = std::max(maxY, p[i][1]);
    }
  }

  // Horizontal face at plate height y over cells [x0, x1) x [z0, z1).
  void flat(MeshArrays& m, Mat mat, double x0, double x1, double z0, double z1, std::int32_t y, bool up) {
    x0 -= ox, x1 -= ox, z0 -= oz, z1 -= oz;
    const float X0 = float(x0 * kCellM), X1 = float(x1 * kCellM), Z0 = float(z0 * kCellM), Z1 = float(z1 * kCellM);
    const float Y = float(y * kPlateM);
    const float p[4][3] = {{X0, Y, Z0}, {X0, Y, Z1}, {X1, Y, Z1}, {X1, Y, Z0}};
    const float t[4][2] = {{float(x0), float(z0)}, {float(x0), float(z1)}, {float(x1), float(z1)}, {float(x1), float(z0)}};
    const float n[3] = {0, up ? 1.0f : -1.0f, 0};
    colour(mat);
    quad(m, p, t, n);
  }

  // Queue a wall on the side of block column [x0, x1) x [z0, z1); they're merged along their length in flush().
  void wall(Mat mat, double x0, double x1, double z0, double z1, int dir, std::int32_t y0, std::int32_t y1) {
    if (y1 <= y0) return;
    const double plane = dir == 0 ? x1 : dir == 1 ? x0 : dir == 2 ? z1 : z0;
    const double t0 = dir < 2 ? z0 : x0, t1 = dir < 2 ? z1 : x1;
    walls.push_back({dir, plane, y0, y1, mat, t0, t1});
  }

  void flush(MeshArrays& m) {
    std::sort(walls.begin(), walls.end(), [](const Wall& a, const Wall& b) {
      if (a.dir != b.dir) return a.dir < b.dir;
      if (a.plane != b.plane) return a.plane < b.plane;
      if (a.y0 != b.y0) return a.y0 < b.y0;
      if (a.y1 != b.y1) return a.y1 < b.y1;
      if (a.mat != b.mat) return a.mat < b.mat;
      return a.t0 < b.t0;
    });
    for (std::size_t i = 0; i < walls.size();) {
      Wall w = walls[i];
      std::size_t j = i + 1;
      while (j < walls.size() && walls[j].dir == w.dir && walls[j].plane == w.plane && walls[j].y0 == w.y0 &&
             walls[j].y1 == w.y1 && walls[j].mat == w.mat && walls[j].t0 == w.t1) {
        w.t1 = walls[j].t1;
        ++j;
      }
      if (w.dir < 2) emitWall(m, w.mat, w.plane, w.plane, w.t0, w.t1, w.dir, w.y0, w.y1);
      else emitWall(m, w.mat, w.t0, w.t1, w.plane, w.plane, w.dir, w.y0, w.y1);
      i = j;
    }
    walls.clear();
  }

  // Vertical face on the side of a column, from plate y0 up to y1. `dir`: 0 +x, 1 -x, 2 +z, 3 -z. For dir 0 and 1 the
  // face is at x1 and x0 respectively (pass the same x twice for a merged wall), likewise z for 2 and 3.
  void emitWall(MeshArrays& m, Mat mat, double x0, double x1, double z0, double z1, int dir, std::int32_t y0, std::int32_t y1) {
    colour(mat);
    x0 -= ox, x1 -= ox, z0 -= oz, z1 -= oz;
    const float Y0 = float(y0 * kPlateM), Y1 = float(y1 * kPlateM);
    float p[4][3], n[3] = {0, 0, 0};
    float u0, u1;
    if (dir < 2) {
      const float X = float((dir == 0 ? x1 : x0) * kCellM);
      const float Z0 = float(z0 * kCellM), Z1 = float(z1 * kCellM);
      const float q[4][3] = {{X, Y0, Z0}, {X, Y1, Z0}, {X, Y1, Z1}, {X, Y0, Z1}};
      std::copy(&q[0][0], &q[0][0] + 12, &p[0][0]);
      n[0] = dir == 0 ? 1.0f : -1.0f;
      u0 = float(z0);
      u1 = float(z1);
    } else {
      const float Z = float((dir == 2 ? z1 : z0) * kCellM);
      const float X0 = float(x0 * kCellM), X1 = float(x1 * kCellM);
      const float q[4][3] = {{X0, Y0, Z}, {X0, Y1, Z}, {X1, Y1, Z}, {X1, Y0, Z}};
      std::copy(&q[0][0], &q[0][0] + 12, &p[0][0]);
      n[2] = dir == 2 ? 1.0f : -1.0f;
      u0 = float(x0);
      u1 = float(x1);
    }
    const float t[4][2] = {{u0, float(y0)}, {u0, float(y1)}, {u1, float(y1)}, {u1, float(y0)}};
    quad(m, p, t, n);
  }
};

}  // namespace

std::size_t ChunkMesh::triangles() const { return mesh.triangles(); }

namespace {
// The coldest and warmest daily mean any column of the chunk could have on that day.
void meanRange(const ChunkClimate& m, double yf, float& lo, float& hi) {
  const float c = seasonCurve(yf);
  const float a = m.swingMin * c, b = m.swingMax * c;
  lo = m.tMin + std::min(a, b) - 1;
  hi = m.tMax + std::max(a, b) - 1;
}
}  // namespace

bool ChunkClimate::snowPossible(double yf) const {
  if (yf < 0) return false;
  float lo, hi;
  meanRange(*this, yf, lo, hi);
  return lo < 1.0f;  // snowChance is 0 at +1 C and warmer
}

bool ChunkClimate::snowEverywhere(double yf) const {
  if (yf < 0) return false;
  float lo, hi;
  meanRange(*this, yf, lo, hi);
  return hi <= -2.0f;  // snowChance is 1 at -2 C and colder (water aside, which never changes)
}

bool ChunkClimate::iceEverywhere(double yf) const {
  if (!water) return true;
  if (yf < 0) return false;
  float lo, hi;
  meanRange(*this, yf, lo, hi);
  return hi <= (sea ? -6.0f : -2.0f);  // freezeBelow() of its warmest water
}

bool ChunkClimate::sameSnow(double a, double b) const {
  if (a == b) return true;
  // Water freezes only on days colder than any that bring snow.
  if (!snowPossible(a) && !snowPossible(b)) return true;
  return snowEverywhere(a) && snowEverywhere(b) && iceEverywhere(a) && iceEverywhere(b);
}

EditSnapshot snapshotEdits(const Terrain& t, std::int64_t cx, std::int64_t cz) {
  EditSnapshot s;
  for (std::int64_t dx = -1; dx <= 1; ++dx)
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
      auto it = t.edits().find(chunkKey(cx + dx, cz + dz));
      if (it == t.edits().end()) continue;
      for (auto& [k, m] : it->second) {
        const CellPos c = cellFromKey(it->first, k);
        s.columns[EditSnapshot::key(c.x, c.z)].push_back({std::int32_t(c.y), m});
      }
    }
  return s;
}

void meshChunk(const Terrain& t, std::int64_t cx, std::int64_t cz, int lod, const EditSnapshot& edits, ChunkMesh& out,
               double snowYear) {
  lod = std::clamp(lod, 0, 2);
  const int S = 1 << lod;               // cells per block
  const int N = kChunkCells / S;        // blocks per chunk side
  out.cx = cx;
  out.cz = cz;
  out.lod = lod;
  out.mesh = {};
  Builder b{out};
  b.ox = double(cx * kChunkCells);
  b.oz = double(cz * kChunkCells);

  // Columns for the chunk plus a one-block border (for the sides at the chunk's edge).
  const int W = N + 2;
  std::vector<ColumnRuns> cols(std::size_t(W * W));
  std::shared_ptr<const ChunkColumns> own = lod == 0 ? t.chunk(cx, cz) : nullptr;
  for (int bz = -1; bz <= N; ++bz)
    for (int bx = -1; bx <= N; ++bx) {
      ColumnRuns& c = cols[std::size_t((bz + 1) * W + (bx + 1))];
      const std::int64_t x = cx * kChunkCells + std::int64_t(bx) * S + S / 2;
      const std::int64_t z = cz * kChunkCells + std::int64_t(bz) * S + S / 2;
      if (lod == 0) {
        const bool inside = bx >= 0 && bz >= 0 && bx < N && bz < N;
        c.col = inside ? own->at(bx, bz) : t.column(x, z);
        auto it = edits.columns.find(EditSnapshot::key(x, z));
        if (it != edits.columns.end()) c.edits = &it->second;
      } else {
        c.col = t.generator().column(x, z);
      }
      // Today's ice on open water, unless an edit (a hole cut in it, or something placed there) says otherwise.
      if (frozenOver(c.col, snowYear)) {
        bool edited = false;
        if (c.edits)
          for (auto& [y, m] : *c.edits) edited = edited || y == kIceY;
        if (!edited) {
          if (c.edits) c.own = *c.edits;
          c.own.push_back({kIceY, Mat::Ice});
          c.edits = &c.own;
        }
      }
      buildRuns(c);
    }
  auto at = [&](int bx, int bz) -> const ColumnRuns& { return cols[std::size_t((bz + 1) * W + (bx + 1))]; };

  // The chunk's climate, for deciding later whether a new day's snow could change it.
  out.snowYear = snowYear;
  ChunkClimate& cl = out.climate;
  cl.tMin = cl.swingMin = 1e9f;
  cl.tMax = cl.swingMax = -1e9f;
  for (int bz = 0; bz < N; ++bz)
    for (int bx = 0; bx < N; ++bx) {
      const Column& col = at(bx, bz).col;
      cl.tMin = std::min(cl.tMin, col.temperature);
      cl.tMax = std::max(cl.tMax, col.temperature);
      const float sw = seasonalSwing(col.biome);
      cl.swingMin = std::min(cl.swingMin, sw);
      cl.swingMax = std::max(cl.swingMax, sw);
      if (col.height <= kIceY) {
        cl.water = true;
        cl.sea = cl.sea || col.biome == Biome::Ocean;
      }
    }

  // Tops, merged into rectangles of the same height and material. Snow lies on the uppermost one in a cold season.
  std::map<std::pair<std::int32_t, int>, std::bitset<kChunkCells * kChunkCells>> tops;
  for (int bz = 0; bz < N; ++bz)
    for (int bx = 0; bx < N; ++bx) {
      const ColumnRuns& c = at(bx, bz);
      for (int i = 0; i < c.n; ++i) {
        const std::int32_t y = c.runs[std::size_t(i)].second;
        Mat m = c.mat(y - 1);
        if (i == c.n - 1 && snowYear >= 0 && m != Mat::Snow && m != Mat::Ice) {
          const std::int64_t x = cx * kChunkCells + std::int64_t(bx) * S + S / 2;
          const std::int64_t z = cz * kChunkCells + std::int64_t(bz) * S + S / 2;
          if (y > 0 && snowy(x, z, c.col, snowYear)) m = Mat::Snow;
        }
        tops[{y, int(m)}].set(std::size_t(bz * N + bx));
      }
    }
  const double ox = double(cx * kChunkCells), oz = double(cz * kChunkCells);
  for (auto& [key, mask] : tops) {
    auto bits = mask;
    MeshArrays& m = out.mesh;
    const Mat mat = Mat(key.second);
    for (int bz = 0; bz < N; ++bz)
      for (int bx = 0; bx < N; ++bx) {
        if (!bits.test(std::size_t(bz * N + bx))) continue;
        int w = 1;
        while (bx + w < N && bits.test(std::size_t(bz * N + bx + w))) ++w;
        int h = 1;
        for (;;) {
          if (bz + h >= N) break;
          bool row = true;
          for (int k = 0; k < w && row; ++k) row = bits.test(std::size_t((bz + h) * N + bx + k));
          if (!row) break;
          ++h;
        }
        for (int j = 0; j < h; ++j)
          for (int k = 0; k < w; ++k) bits.reset(std::size_t((bz + j) * N + bx + k));
        b.flat(m, mat, ox + bx * S, ox + (bx + w) * S, oz + bz * S, oz + (bz + h) * S, key.first, true);
      }
  }

  // Undersides (overhangs left by digging) and sides.
  const int dxs[4] = {1, -1, 0, 0}, dzs[4] = {0, 0, 1, -1};
  for (int bz = 0; bz < N; ++bz)
    for (int bx = 0; bx < N; ++bx) {
      const ColumnRuns& c = at(bx, bz);
      const double x0 = ox + bx * S, x1 = x0 + S, z0 = oz + bz * S, z1 = z0 + S;
      for (int i = 0; i < c.n; ++i) {
        const std::int32_t lo = c.runs[std::size_t(i)].first;
        if (lo > kBottom) b.flat(out.mesh, c.mat(lo), x0, x1, z0, z1, lo, false);
      }
      for (int d = 0; d < 4; ++d) {
        const int nx = bx + dxs[d], nz = bz + dzs[d];
        const ColumnRuns& nb = at(nx, nz);
        const bool edge = nx < 0 || nz < 0 || nx >= N || nz >= N;
        // At the chunk's edge, hang the wall a little lower than the neighbour, so chunks drawn at different detail
        // don't leave cracks between them.
        const std::int32_t skirt = edge ? 2 * S : 0;
        for (int i = 0; i < c.n; ++i) {
          std::int32_t lo = c.runs[std::size_t(i)].first, hi = c.runs[std::size_t(i)].second;
          // Subtract the neighbour's solid runs from [lo, hi), walking down from the top.
          std::int32_t y = hi;
          while (y > lo) {
            // The neighbour's run that covers y - 1, if any.
            std::int32_t coverLo = 0;
            bool covered = false;
            for (int j = 0; j < nb.n; ++j) {
              std::int32_t nlo = nb.runs[std::size_t(j)].first, nhi = nb.runs[std::size_t(j)].second;
              if (j == nb.n - 1) nhi -= skirt;
              if (y - 1 >= nlo && y - 1 < nhi) {
                covered = true;
                coverLo = nlo;
              }
            }
            if (covered) {
              y = coverLo;
              continue;
            }
            // Exposed from y down to the next neighbour run (or this run's bottom).
            std::int32_t stop = lo;
            for (int j = 0; j < nb.n; ++j) {
              std::int32_t nhi = nb.runs[std::size_t(j)].second;
              if (j == nb.n - 1) nhi -= skirt;
              if (nhi < y && nhi > stop) stop = nhi;
            }
            stop = std::max(stop, std::max(lo, y - 512));  // never a wall deeper than ~60 m
            // Split by material, top down.
            std::int32_t top = y;
            Mat cur = c.mat(y - 1);
            for (std::int32_t k = y - 1; k >= stop; --k) {
              const Mat mk = c.mat(k);
              if (mk != cur) {
                b.wall(cur, x0, x1, z0, z1, d, k + 1, top);
                top = k + 1;
                cur = mk;
              }
            }
            b.wall(cur, x0, x1, z0, z1, d, stop, top);
            y = stop;
            if (y <= lo) break;
          }
        }
      }
    }
  b.flush(out.mesh);
  out.minY = b.minY;
  out.maxY = b.maxY;
}

}  // namespace pb::world
