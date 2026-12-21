// Reference outputs of the C++ game, for checking the C# port against (sbox/Tests/ref). Each mode prints what the
// same-named mode of `dotnet run -- ref <mode>` in sbox/Tests prints; tools/compare_ref.sh runs both and compares.
// Build it with tools/build_pbref.sh (it links the libraries of the native CMake build in build/). Run from the
// repository root, since it reads data/.
//   ./pbref core            scenes, hashes and blueprints from fixed scripts
//   ./pbref world           world generation, terrain, meshes, water and waves, as exact bits
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "core/blueprint/Blueprint.hpp"
#include "core/command/Commands.hpp"
#include "world/Climate.hpp"
#include "world/Terrain.hpp"
#include "world/TerrainMesher.hpp"
#include "world/WaterSurface.hpp"
#include "world/Waves.hpp"
#include "world/WorldGen.hpp"

using namespace pb;

static PartLibrary g_lib;
static world::FeatureLibrary g_features;

// Exact bits of a number, for comparing without rounding.
static unsigned long long dbits(double v) {
  std::uint64_t u;
  std::memcpy(&u, &v, 8);
  return (unsigned long long)u;
}
static unsigned fbits(float v) {
  std::uint32_t u;
  std::memcpy(&u, &v, 4);
  return u;
}
// FNV-1a over little-endian bytes.
struct Fnv {
  std::uint64_t h = 14695981039346656037ull;
  void add(std::uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) {
      h ^= (v >> (8 * i)) & 0xff;
      h *= 1099511628211ull;
    }
  }
  void addf(float v) { add(fbits(v), 4); }
};

// Random edits (the same script as command_tests' fuzz, with every pick in a fixed order): prints the hash after
// each step and after undoing and redoing everything, and a blueprint of the end state.
static void coreFuzz(unsigned seed) {
  Scene s(g_lib);
  History h;
  std::mt19937 rng(seed);
  auto pick = [&](int n) { return int(rng() % unsigned(n)); };
  for (int step = 0; step < 300; ++step) {
    const auto& parts = s.parts();
    int kind = parts.empty() ? 0 : pick(10);
    std::vector<Command> cmds;
    if (kind < 5) {
      std::string id = g_lib.part(PartIndex(pick(int(g_lib.partCount())))).id;
      std::int64_t x = 10 * (pick(12) - 6);
      std::int64_t z = 10 * (pick(12) - 6);
      Orientation rot = Orientation::yaw(pick(4));
      ColorIndex color = ColorIndex(pick(int(g_lib.colorCount())));
      PartInstance p{s.allocateId(), g_lib.findPart(id), 0, {x, 0, z}, rot, color, 0, 0};
      if (!parts.empty() && pick(2)) {
        TickBox b = s.worldBounds(parts[std::size_t(pick(int(parts.size())))]);
        p.pos.x = b.min.x + 10 * pick(3);
        p.pos.z = b.min.z + 10 * pick(3);
        p.pos.y = b.max.y;
      }
      TickBox local = place(g_lib.part(p.def).bounds, p.rot, {0, 0, 0});
      p.pos = p.pos - IVec3{local.min.x, 0, local.min.z};
      cmds.push_back(PlaceParts{{p}});
    } else if (kind < 7) {
      cmds.push_back(RemoveParts{{parts[std::size_t(pick(int(parts.size())))].id}});
    } else if (kind < 9) {
      PartId id = parts[std::size_t(pick(int(parts.size())))].id;
      cmds.push_back(PaintParts{{id}, {ColorIndex(pick(int(g_lib.colorCount())))}});
    } else {
      PartInstance m = parts[std::size_t(pick(int(parts.size())))];
      m.pos.x += 10 * (pick(3) - 1);
      m.pos.z += 10 * (pick(3) - 1);
      cmds.push_back(MoveParts{{m}});
    }
    std::string err;
    bool ok = h.run(s, std::move(cmds), &err);
    std::printf("%u %d %d %zu %zu %016" PRIx64 " %s\n", seed, step, int(ok), s.partCount(), s.connectionCount(), s.stateHash(),
                err.c_str());
  }
  BlueprintMeta meta;
  meta.name = "fuzz " + std::to_string(seed);
  std::printf("%s", writeBlueprint(blueprintFromScene(s, {}, meta), g_lib).c_str());
  int undone = 0;
  while (h.undo(s)) ++undone;
  std::printf("undone %d %zu %016" PRIx64 "\n", undone, s.partCount(), s.stateHash());
  int redone = 0;
  while (h.redo(s)) ++redone;
  std::printf("redone %d %zu %016" PRIx64 "\n", redone, s.partCount(), s.stateHash());
}

static int core() {
  for (unsigned seed = 1; seed <= 12; ++seed) coreFuzz(seed);
  // Every part in every orientation: bounds, connectors and keep-out placement checks against a brick.
  Scene s(g_lib);
  PlacementOptions loose;
  loose.requireConnection = false;
  s.addPart({1, g_lib.findPart("pb:brick_2x4"), 0, {0, 0, 0}, {}, 0, 0, 0}, loose);
  for (std::size_t i = 0; i < g_lib.partCount(); ++i)
    for (int o = 0; o < Orientation::kCount; ++o) {
      Placement p{PartIndex(i), 0, {0, 12, 0}, Orientation::fromIndex(o)};
      PlacementResult r = s.evaluate(p, loose);
      TickBox b = place(g_lib.part(PartIndex(i)).bounds, p.rot, p.pos);
      std::printf("%s %d %d %zu %zu %s | %lld %lld %lld %lld %lld %lld\n", g_lib.part(PartIndex(i)).id.c_str(), o, int(r.valid),
                  r.connections.size(), r.blockers.size(), r.reason.c_str(), (long long)b.min.x, (long long)b.min.y,
                  (long long)b.min.z, (long long)b.max.x, (long long)b.max.y, (long long)b.max.z);
    }
  return 0;
}

// ---- world ----

// A world's spawn, columns and climate at points near and far, rivers across the spawn, and features about it.
static void worldGen(std::uint64_t seed, int version) {
  using namespace pb::world;
  WorldSettings s;
  s.seed = seed;
  s.generatorVersion = version;
  WorldGen g(s, &g_features);
  std::int64_t sx = 0, sz = 0;
  g.findSpawn(sx, sz);
  std::printf("world %llu v%d spawn %lld %lld half %lld infinite %d\n", (unsigned long long)seed, version, (long long)sx,
              (long long)sz, (long long)g.halfCells(), int(g.infinite()));
  for (int k = 0; k < 40; ++k) {
    const std::int64_t dx = (k * 7919) % 2001 - 1000, dz = (k * 6271) % 2001 - 1000;
    const std::int64_t scale = k < 20 ? 3 : g.infinite() ? 40000 : 6;
    const std::int64_t x = sx + dx * scale, z = sz + dz * scale;
    const double mx = (double(x) + 0.5) * kCellM, mz = (double(z) + 0.5) * kCellM;
    const Column c = g.column(x, z);
    double cont = 0, mask = 0, edge = 0;
    const double e = g.elevationM(mx, mz, &cont, &mask, &edge);
    const double cold = g.coldness(mx, mz), base = g.baseTemperature(mx, mz);
    const WorldGen::Region r = g.region(mx, mz);
    const double pe = g.plateEdge(mx, mz);
    const WorldGen::River rv = g.river(mx, mz);
    const TopoPatch* tp = g.topoAt(mx, mz);
    std::printf("p %lld %lld | %d %d %d %d %d %x %x | %llx %llx %llx %llx | %llx %llx | %d %llx %lld %lld | %llx | %llx %llx %llx %llx %llx %llx | %s\n",
                (long long)x, (long long)z, c.height, int(c.surface), int(c.sub), int(c.subDepth), int(c.biome),
                fbits(c.temperature), fbits(c.moisture), dbits(e), dbits(cont), dbits(mask), dbits(edge), dbits(cold),
                dbits(base), int(r.biome), dbits(r.edge), (long long)r.i, (long long)r.j, dbits(pe), dbits(rv.bank),
                dbits(rv.width), dbits(rv.flowX), dbits(rv.flowZ), dbits(rv.delta), dbits(rv.deltaLevel),
                tp ? tp->id.c_str() : "-");
  }
  // Rivers: a line through the spawn, every 50 m for 30 km; the points within 300 m of a bank.
  if (version >= 5) {
    int near = 0;
    for (int k = -300; k < 300; ++k) {
      const double mx = (double(sx) + 0.5) * kCellM + k * 50.0, mz = (double(sz) + 0.5) * kCellM + k * 17.0;
      const WorldGen::River rv = g.river(mx, mz);
      if (rv.bank > 300) continue;
      ++near;
      std::printf("r %d %llx %llx %llx %llx %llx %llx\n", k, dbits(rv.bank), dbits(rv.width), dbits(rv.flowX),
                  dbits(rv.flowZ), dbits(rv.delta), dbits(rv.deltaLevel));
    }
    std::printf("rivers %d\n", near);
  }
  // Features of the nine chunks about the spawn.
  const std::int64_t cx = floorDiv(sx, kChunkCells), cz = floorDiv(sz, kChunkCells);
  for (std::int64_t j = -1; j <= 1; ++j)
    for (std::int64_t i = -1; i <= 1; ++i) {
      std::vector<Feature> fs;
      g.features(cx + i, cz + j, fs);
      std::printf("f %lld %lld %zu\n", (long long)(cx + i), (long long)(cz + j), fs.size());
      for (const Feature& f : fs)
        std::printf("  %llu %d %llx %llx %llx %x %x %d %x\n", (unsigned long long)f.id, int(f.def), dbits(f.x),
                    dbits(f.y), dbits(f.z), fbits(f.yaw), fbits(f.scale), int(f.biome), fbits(f.temperature));
    }
}

static void printMesh(const char* what, const pb::world::ChunkMesh& m) {
  Fnv h;
  for (float v : m.mesh.pos) h.addf(v);
  for (float v : m.mesh.nrm) h.addf(v);
  for (float v : m.mesh.uv) h.addf(v);
  for (std::uint8_t v : m.mesh.col) h.add(v, 1);
  const auto& c = m.climate;
  std::printf("%s lod %d tris %zu y %x %x hash %016" PRIx64 " climate %x %x %x %x %d %d\n", what, m.lod, m.triangles(),
              fbits(m.minY), fbits(m.maxY), h.h, fbits(c.tMin), fbits(c.tMax), fbits(c.swingMin), fbits(c.swingMax),
              int(c.water), int(c.sea));
}

// Terrain about a world's spawn and its nearest water: meshes at each detail, with and without snow, after digging and
// building; the surface, rays and studs; the water surface's samples and rings.
static void terrainRef(std::uint64_t seed, int version) {
  using namespace pb::world;
  WorldSettings s;
  s.seed = seed;
  s.generatorVersion = version;
  WorldGen g(s, &g_features);
  Terrain t(g);
  std::int64_t sx = 0, sz = 0;
  g.findSpawn(sx, sz);
  // The nearest water east of the spawn (or the spawn itself, if none within 18 km).
  std::int64_t wx = sx;
  for (std::int64_t x = sx; x < sx + 60000; x += 7)
    if (g.column(x, sz).height <= kIceY) {
      wx = x;
      break;
    }
  std::printf("terrain %llu v%d spawn %lld %lld water %lld\n", (unsigned long long)seed, version, (long long)sx,
              (long long)sz, (long long)wx);
  for (std::int64_t px : {sx, wx}) {
    const std::int64_t cx = floorDiv(px, kChunkCells), cz = floorDiv(sz, kChunkCells);
    for (int lod = 0; lod <= 2; ++lod)
      for (double snow : {-1.0, 0.8125, 0.3125}) {
        ChunkMesh m;
        meshChunk(t, cx, cz, lod, snapshotEdits(t, cx, cz), m, snow);
        char what[64];
        std::snprintf(what, sizeof what, "mesh %lld %lld %g", (long long)cx, (long long)cz, snow);
        printMesh(what, m);
        if (lod == 0 && snow > 0.8) std::printf("same %d %d %d\n", int(m.climate.sameSnow(0.3125, 0.30)),
                                               int(m.climate.sameSnow(0.3125, 0.8125)), int(m.climate.sameSnow(-1, 0.3125)));
      }
  }
  // Dig a pit with a side tunnel, build a tower, cut a hole in the ice.
  const std::int64_t h = t.surfaceY(sx, sz);
  for (std::int64_t y = h - 5; y < h; ++y) t.setCell(sx + 3, y, sz + 2, Mat::Air);
  t.setCell(sx + 4, h - 4, sz + 2, Mat::Air);
  for (std::int64_t y = h; y < h + 6; ++y) t.setCell(sx - 2, y, sz - 1, y % 2 ? Mat::Stone : Mat::Clay);
  t.setIceYear(0.8125);
  t.setCell(wx, kIceY, sz, Mat::Air);
  for (std::int64_t px : {sx, wx}) {
    const std::int64_t cx = floorDiv(px, kChunkCells), cz = floorDiv(sz, kChunkCells);
    ChunkMesh m;
    meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), m, 0.8125);
    printMesh("edited", m);
  }
  for (int k = -3; k <= 3; ++k) {
    const std::int64_t x = sx + k, z = sz + 2;
    std::printf("cell %lld surface %lld top %d water %d open %d frozen %d\n", (long long)x, (long long)t.surfaceY(x, z),
                int(t.cell(x, t.surfaceY(x, z) - 1, z)), int(t.water(wx + k, -2, sz)), int(t.openWater(wx + k, -2, sz)),
                int(t.frozenOver(wx + k, sz)));
  }
  // Rays from above and aslant, and studs about the spawn.
  for (int k = 0; k < 12; ++k) {
    const DVec3 o{double(sx * 10 + k * 7), double(h * 4 + 80 + k), double(sz * 10 - k * 3)};
    const double ax = (k % 4) * 0.3 - 0.45, az = (k % 3) * 0.25 - 0.25;
    const double len = std::sqrt(ax * ax + 1 + az * az);
    const DVec3 d{ax / len, -1 / len, az / len};
    double hitT = 0;
    Dir face = Dir::PosX;
    CellPos cell;
    const bool hit = t.raycastCell(o, d, 1e6, hitT, face, cell);
    std::printf("ray %d %d %llx %d %lld %lld %lld\n", k, int(hit), dbits(hitT), int(face), (long long)cell.x,
                (long long)cell.y, (long long)cell.z);
  }
  int studs = 0;
  long long sum = 0;
  const TickBox around{{sx * 10 - 60, h * 4 - 40, sz * 10 - 60}, {sx * 10 + 60, h * 4 + 40, sz * 10 + 60}};
  t.studsNear(around, [&](IVec3 p) {
    ++studs;
    sum += p.x * 3 + p.y * 5 + p.z * 7;
  });
  std::printf("studs %d %lld intersects %d\n", studs, sum, int(t.intersects(around)));
  // The water surface about the water, without ice: samples and the first three rings.
  t.setIceYear(-1);
  for (std::int64_t i = -6; i <= 6; ++i)
    for (std::int64_t j = -6; j <= 6; ++j) t.chunk(floorDiv(wx, kChunkCells) + i, floorDiv(sz, kChunkCells) + j);
  WaterSurface surf(t);
  const double cxm = (double(wx) + 0.5) * kCellM, czm = (double(sz) + 0.5) * kCellM;
  const int done = surf.update(cxm, czm, 40, 100000);
  std::printf("water update %d tiles %zu\n", done, surf.tiles());
  std::int64_t ai = 0, aj = 0;
  WaterSurface::anchorFor(cxm, czm, ai, aj);
  for (int l = 0; l < 3; ++l) {
    std::vector<float> pos, shore;
    std::vector<std::uint8_t> rgba;
    surf.build(l, ai, aj, pos, rgba, shore);
    Fnv hh;
    for (float v : pos) hh.addf(v);
    for (std::uint8_t v : rgba) hh.add(v, 1);
    for (float v : shore) hh.addf(v);
    std::printf("water ring %d anchor %lld %lld verts %zu hash %016" PRIx64 " changed %d\n", l, (long long)ai,
                (long long)aj, pos.size() / 3, hh.h, int(surf.takeChanged(l)));
  }
  for (int k = 0; k < 8; ++k) {
    const WaterPoint p = waterPoint(t, cxm + k * 3.7 - 10, czm - k * 2.9 + 6);
    std::printf("wp %d %d %d %x %d %x %x %x\n", k, int(p.water), int(p.frozen), fbits(p.depthM), int(p.inland),
                fbits(p.flowX), fbits(p.flowZ), fbits(p.scale));
  }
}

static void wavesRef(std::uint64_t seed) {
  using namespace pb::world;
  const Waves w(seed);
  std::printf("waves %llu wind %x %x max %llx\n", (unsigned long long)seed, fbits(w.windX()), fbits(w.windZ()),
              dbits(w.maxAmplitude()));
  for (const WaveTrain& t : w.trains())
    std::printf("train %x %x %x %x %x %x\n", fbits(t.dirX), fbits(t.dirZ), fbits(t.k), fbits(t.omega), fbits(t.amp),
                fbits(t.phase0));
  for (const WaveTrain& t : w.ripples())
    std::printf("ripple %x %x %x %x %x %x\n", fbits(t.dirX), fbits(t.dirZ), fbits(t.k), fbits(t.omega), fbits(t.amp),
                fbits(t.phase0));
  for (int k = 0; k < 16; ++k) {
    const double x = k * 1234.5 - 9000, z = -k * 777.25 + 3e5, tm = k * 3333.3;
    double dx = 0, dz = 0;
    w.slope(x, z, tm, 0.8, dx, dz);
    std::printf("wave %d %llx %llx %llx %llx %x %x\n", k, dbits(w.seaState(tm)), dbits(w.height(x, z, tm, 0.8)), dbits(dx),
                dbits(dz), fbits(w.phaseAt(k % 4, x, z, tm)), fbits(w.ripplePhaseAt(k % 4, x, z, tm)));
  }
}

static int worldMode() {
  std::string errors;
  if (!g_features.load("data/world/features.json", errors)) {
    std::printf("%s", errors.c_str());
    return 1;
  }
  for (std::uint64_t seed : {1ull, 7ull, 42ull})
    for (int version = 1; version <= 5; ++version) worldGen(seed, version);
  terrainRef(4, 5);
  terrainRef(7, 5);
  terrainRef(9, 4);
  terrainRef(3, 2);
  wavesRef(7);
  wavesRef(8);
  return 0;
}

int main(int argc, char** argv) {
  std::string errors;
  if (!g_lib.loadPack("data", errors)) {
    std::printf("%s", errors.c_str());
    return 1;
  }
  std::string mode = argc > 1 ? argv[1] : "";
  if (mode == "core") return core();
  if (mode == "world") return worldMode();
  std::fprintf(stderr, "usage: pbref core|world\n");
  return 2;
}
