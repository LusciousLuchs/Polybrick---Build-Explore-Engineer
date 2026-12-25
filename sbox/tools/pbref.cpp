// Reference outputs of the C++ game, for checking the C# port against (sbox/Tests/ref). Each mode prints what the
// same-named mode of `dotnet run -- ref <mode>` in sbox/Tests prints; tools/compare_ref.sh runs both and compares.
// Build it with tools/build_pbref.sh (it links the libraries of the native CMake build in build/). Run from the
// repository root, since it reads data/.
//   ./pbref core            scenes, hashes and blueprints from fixed scripts
//   ./pbref world           world generation, terrain, meshes, water and waves, as exact bits
//   ./pbref life            species, and animals living, fighting and being tamed on a test landscape, as exact bits
//   ./pbref survival        scripted survival play (harvest, dig, craft, stations, needs, animals), saved and loaded
//   ./pbref vessel          a boat built, launched, rowed, sailed and anchored in a survival world, saved and loaded
//   ./pbref walker          the first-person body walking, sprinting, sneaking, climbing, jumping, flying and swimming
#include <algorithm>
#include <array>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/blueprint/Blueprint.hpp"
#include "core/command/Commands.hpp"
#include "core/util/Json.hpp"
#include "game/Walker.hpp"
#include "life/Ecosystem.hpp"
#include "render/NatureMesh.hpp"
#include "survival/SurvivalWorld.hpp"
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


// ---- life ---------------------------------------------------------------------------------------------------------

static void addStr(Fnv& h, const std::string& s) {
  for (unsigned char ch : s) h.add(ch, 1);
  h.add(s.size(), 4);
}
static void addD(Fnv& h, double v) { h.add(dbits(v), 8); }
static void addV(Fnv& h, DVec3 v) {
  addD(h, v.x);
  addD(h, v.y);
  addD(h, v.z);
}

// Every field of an animal.
static void addCreature(Fnv& h, const life::Creature& c) {
  h.add(c.id, 4);
  h.add(c.species, 2);
  h.add(c.home, 8);
  h.add(c.group, 4);
  h.add(c.leader, 1);
  h.add(c.young, 1);
  addV(h, c.pos);
  for (float v : {c.yaw, c.speed, c.scale, c.health, c.maxHealth}) h.addf(v);
  h.add(int(c.mode), 1);
  for (float v : {c.modeTime, c.think, c.hold}) h.addf(v);
  h.add(c.target, 4);
  addV(h, c.goal);
  for (float v : {c.cooldown, c.windup, c.struck}) h.addf(v);
  h.add(c.strikes, 1);
  h.addf(c.anger);
  h.add(c.angerAt, 4);
  for (float v : {c.hunger, c.gait, c.hurt, c.stunned, c.deadTime, c.warned, c.zig}) h.addf(v);
  h.add(std::uint32_t(c.avoid), 4);
  h.add(c.rng, 8);
  for (bool b : {c.tame, c.prowler, c.stay, c.lured}) h.add(b, 1);
  h.add(std::uint32_t(c.fed), 4);
  h.add(std::uint32_t(c.feedsNeeded), 4);
  addStr(h, c.name);
  addV(h, c.stayAt);
  for (bool b : {c.flying, c.perched, c.perchDest, c.swimming}) h.add(b, 1);
  addV(h, c.dest);
  for (float v : {c.vy, c.flap, c.glide}) h.addf(v);
  h.add(std::uint32_t(c.eggs), 4);
  addD(h, c.laid);
  h.add(std::uint64_t(c.crowed), 8);
  h.add(c.female, 1);
  for (float v : {c.grow, c.adultScale}) h.addf(v);
  addD(h, c.milked);
  addD(h, c.shornAt);
  h.add(c.shorn, 1);
}

static void printCreature(const life::Ecosystem& e, const life::Creature& c) {
  Fnv h;
  addCreature(h, c);
  std::printf("c %u %s %s %llx %llx %llx %x %x %u %llx\n", c.id, e.species().def(c.species).id.c_str(),
              life::modeName(c.mode), dbits(c.pos.x), dbits(c.pos.y), dbits(c.pos.z), fbits(c.yaw), fbits(c.health),
              c.target, (unsigned long long)h.h);
}

static void printHit(const char* what, const life::HitEvent& x) {
  Fnv h;
  addV(h, x.point);
  addV(h, x.dir);
  addV(h, x.knock);
  std::printf("%s %u %u %u %x %d %x %d %llx\n", what, x.attacker, x.victim, unsigned(x.victimSpecies), fbits(x.damage),
              int(x.type), fbits(x.venom), int(x.killed), (unsigned long long)h.h);
}

// A test landscape: terraced hills, lakes, biomes in 120 m squares, a tree trunk in every 23 m square, berry bushes.
struct Land : life::Habitat {
  double amp;
  explicit Land(double a) : amp(a) {}
  double groundY(double x, double z) const override {
    const double h = amp * (std::sin(x * 0.031) + 0.8 * std::cos(z * 0.027)) + 0.3 * std::sin((x - z) * 0.11);
    return std::floor(h / 0.12) * 0.12;
  }
  bool water(double x, double z) const override { return std::sin(x * 0.013) + std::cos(z * 0.017) > 1.25; }
  double waterY(double x, double z) const override { return groundY(x, z) + 0.4; }
  world::Biome biome(double x, double z) const override {
    static const world::Biome kB[] = {world::Biome::Grasslands, world::Biome::TemperateForest, world::Biome::Savannah,
                                      world::Biome::Taiga,      world::Biome::Jungle,          world::Biome::Desert,
                                      world::Biome::Swamp,      world::Biome::Tundra,          world::Biome::TropicalCoast,
                                      world::Biome::Mountains};
    const long long bx = (long long)std::floor(x / 120), bz = (long long)std::floor(z / 120);
    return kB[((bx * 7 + bz * 13) % 10 + 10) % 10];
  }
  static void trunk(long long i, long long j, double& cx, double& cz) {
    cx = i * 23.0 + 5 + (j % 3) * 4;
    cz = j * 23.0 + 7 + (i % 2) * 6;
  }
  bool blocked(DVec3 lo, DVec3 hi) const override {
    const long long i0 = (long long)std::floor((lo.x - 22) / 23), i1 = (long long)std::floor((hi.x + 4) / 23);
    const long long j0 = (long long)std::floor((lo.z - 22) / 23), j1 = (long long)std::floor((hi.z + 4) / 23);
    for (long long i = i0; i <= i1; ++i)
      for (long long j = j0; j <= j1; ++j) {
        double cx, cz;
        trunk(i, j, cx, cz);
        const double base = groundY(cx, cz);
        if (lo.x < cx + 0.35 && cx - 0.35 < hi.x && lo.z < cz + 0.35 && cz - 0.35 < hi.z && lo.y < base + 6 && base < hi.y)
          return true;
      }
    return false;
  }
  bool nearestTrunk(DVec3 near, double radius, double up, DVec3& at) const {
    double best = radius;
    bool found = false;
    const long long i0 = (long long)std::floor((near.x - radius - 22) / 23), i1 = (long long)std::floor((near.x + radius + 4) / 23);
    const long long j0 = (long long)std::floor((near.z - radius - 22) / 23), j1 = (long long)std::floor((near.z + radius + 4) / 23);
    for (long long i = i0; i <= i1; ++i)
      for (long long j = j0; j <= j1; ++j) {
        double cx, cz;
        trunk(i, j, cx, cz);
        const double d = std::hypot(cx - near.x, cz - near.z);
        if (d < best) {
          best = d;
          at = {cx, groundY(cx, cz) + up, cz};
          found = true;
        }
      }
    return found;
  }
  bool findFood(Food f, DVec3 near, double radius, DVec3& at) const override {
    if (f == Food::TallTree) return nearestTrunk(near, radius, 0, at);
    double best = radius;
    bool found = false;
    const long long i0 = (long long)std::floor((near.x - radius - 4) / 17), i1 = (long long)std::floor((near.x + radius + 4) / 17);
    const long long j0 = (long long)std::floor((near.z - radius - 12) / 17), j1 = (long long)std::floor((near.z + radius + 4) / 17);
    for (long long i = i0; i <= i1; ++i)
      for (long long j = j0; j <= j1; ++j) {
        if (((i * 5 + j * 3) % 4 + 4) % 4 != 0) continue;
        const double bx = i * 17.0 + 3, bz = j * 17.0 + 11;
        const double d = std::hypot(bx - near.x, bz - near.z);
        if (d < best) {
          best = d;
          at = {bx, groundY(bx, bz), bz};
          found = true;
        }
      }
    return found;
  }
  bool findPerch(DVec3 near, double radius, DVec3& at) const override { return nearestTrunk(near, radius, 6, at); }
};

static void printAll(const life::Ecosystem& e) {
  std::printf("creatures %zu tame %d\n", e.creatures().size(), e.tameCount());
  for (const life::Creature& c : e.creatures()) printCreature(e, c);
}

static unsigned long long summary(const life::Ecosystem& e) {
  Fnv h;
  for (const life::Creature& c : e.creatures()) addCreature(h, c);
  return (unsigned long long)h.h;
}

// The nearest living animal within `r` of p (the first in the list on a tie), or null. `tameable`: only wild ones that
// can be tamed.
static const life::Creature* nearest(const life::Ecosystem& e, DVec3 p, double r, bool tameToo, bool tameable = false) {
  const life::Creature* best = nullptr;
  double bd = r;
  for (const life::Creature& c : e.creatures()) {
    if (!c.alive() || (c.tame && !tameToo)) continue;
    if (tameable && (c.tame || !e.species().def(c.species).tameable())) continue;
    const double d = std::hypot(c.pos.x - p.x, c.pos.z - p.z);
    if (d < bd) {
      bd = d;
      best = &c;
    }
  }
  return best;
}

// Sixteen kinds of animal, alone or in groups, in a ring round `at`.
static void menagerie(life::Ecosystem& e, const life::SpeciesLibrary& lib, const Land& land, DVec3 at) {
  const char* const ids[] = {"pb:deer",  "pb:wolf",     "pb:bear",          "pb:seagull", "pb:swan",  "pb:wild_chicken",
                             "pb:cow",   "pb:sheep",    "pb:elephant",      "pb:lion",    "pb:duck",  "pb:giant_spider",
                             "pb:goose", "pb:horse",    "pb:giant_scorpion", "pb:boar"};
  int k = 0;
  for (const char* id : ids) {
    const life::SpeciesIndex s = lib.find(id);
    const std::uint32_t g = e.newGroup();
    const int n = 1 + k % 3;
    for (int i = 0; i < n; ++i) {
      const double a = k * 0.7 + i * 0.3, r = 10 + k * 1.5 + i;
      const double x = at.x + std::sin(a) * r, z = at.z + std::cos(a) * r;
      const std::uint32_t c = e.spawn(s, {x, land.water(x, z) ? land.waterY(x, z) : land.groundY(x, z), z}, n > 1 ? g : 0,
                                      i == 0 && n > 1, i == 2);
      if (k == 5 || k == 6 || k == 7) e.makeTame(c, 100);  // the chickens, cows and sheep are someone's
    }
    ++k;
  }
  std::printf("menagerie %zu\n", e.creatures().size());
}

// One long run: the player walks over the land through days and nights and does things to the animals.
static void lifeRun(const life::SpeciesLibrary& lib, std::uint64_t seed, double amp, float radius, int maxCreatures,
                    float safe, bool sunGiven, int steps) {
  using namespace pb::life;
  std::printf("run %llu %x %x %d %x %d\n", (unsigned long long)seed, fbits(float(amp)), fbits(radius), maxCreatures,
              fbits(safe), int(sunGiven));
  const Land land(amp);
  Ecosystem e(lib);
  e.setSeed(seed);
  e.spawnRadius = radius;
  e.despawnRadius = radius + 64;
  e.maxCreatures = std::size_t(maxCreatures);
  e.safeRadius = safe;
  e.safeCentre = {10, 0, 5};
  e.healthScale = 1.25f;
  e.enemySpawnScale = 1.5f;
  Clock clk;
  clk.daySeconds = 240;
  clk.time = 100;
  const char* const held[] = {"", "pb:berries", "pb:raw_meat", "pb:wild_grain", "pb:bread"};
  const float dt = 0.05f;
  Observer o;
  for (int step = 0; step < steps; ++step) {
    const double t = step * double(dt);
    clk.time += dt;
    if (step == steps / 2) clk.time += 0.4 * clk.daySeconds;  // slept
    const double day = clk.time / clk.daySeconds;
    clk.timeOfDay = float(std::fmod(day, 1.0));
    clk.season = std::uint8_t(int(day) % 4);
    if (sunGiven) {
      clk.sunHeight = float(std::sin(2 * 3.14159265358979323846 * (double(clk.timeOfDay) - 0.25)) * 0.8 - 0.1);
      clk.sunNoon = 0.7f;
    }
    double px = 30 * std::sin(t * 0.02) + t * 0.5, pz = 25 * std::cos(t * 0.031);
    if (step >= steps / 3 && step < steps / 3 + 60) px += 5000;  // off far away, and back
    o.pos = {px, land.groundY(px, pz), pz};
    o.present = step % 500 < 470;
    o.sprinting = std::fmod(t, 20.0) < 3;
    o.sneaking = std::fmod(t, 20.0) >= 10 && std::fmod(t, 20.0) < 13;
    o.held = held[int(t / 15) % 5];
    o.heldFood = !o.held.empty();
    if (step == 10 || step == steps * 2 / 3) menagerie(e, lib, land, o.pos);
    e.update(dt, land, o, clk);
    for (const HitEvent& x : e.takeHits()) printHit("hit", x);
    for (const Notice& n : e.takeNotices()) std::printf("notice %u %d %s\n", n.creature, int(n.always), n.text.c_str());
    for (std::uint32_t th : e.takeThefts()) std::printf("theft %d %u\n", step, th);
    if (step % 70 == 35) {
      if (const Creature* c = nearest(e, o.pos, 120, false)) {
        const std::uint32_t id = c->id;
        double dx = c->pos.x - o.pos.x, dz = c->pos.z - o.pos.z;
        const double l = std::hypot(dx, dz);
        if (l > 1e-9) dx /= l, dz /= l;
        else dx = 1, dz = 0;
        const bool ok = e.hit(id, 8.0f + float(step % 5) * 3, DamageType(step % 6), e.center(*c), {dx, 0, dz}, clk);
        std::printf("strike %d %u %d\n", step, id, int(ok));
        for (const HitEvent& x : e.takeHits()) printHit("hit", x);
      }
    }
    if (step % 110 == 55)
      if (const Creature* c = nearest(e, o.pos, 120, false)) {
        std::printf("stagger %d %u\n", step, c->id);
        e.stagger(c->id, 1.5f);
      }
    if (step % 50 == 20 && !o.held.empty())
      if (const Creature* c = nearest(e, o.pos, 25, true)) {
        const std::uint32_t id = c->id;
        const FeedResult r = e.feed(id, o.held, o, clk, 0.7f);
        std::printf("feed %d %u %s %d %d %d\n", step, id, o.held.c_str(), int(r.what), r.fed, r.needed);
      }
    if (step % 100 == 70)
      if (const Creature* c = nearest(e, o.pos, 25, false, true)) {
        const std::uint32_t id = c->id;
        const std::string food = e.species().def(c->species).tameFoods[0];
        const FeedResult r = e.feed(id, food, o, clk, 0.5f);
        std::printf("feed %d %u %s %d %d %d\n", step, id, food.c_str(), int(r.what), r.fed, r.needed);
      }
    if (step % 400 == 200) std::printf("call %d %d\n", step, e.callTame(o.pos, 60));
    if (step % 300 == 150) e.disturb(o.pos, 18);
    if (step % 600 == 300) {  // three more animals tamed on the spot
      std::vector<std::uint32_t> ids;
      for (const Creature& c : e.creatures())
        if (c.alive() && !c.tame && ids.size() < 3 && std::hypot(c.pos.x - o.pos.x, c.pos.z - o.pos.z) < 60) ids.push_back(c.id);
      for (std::uint32_t id : ids) {
        e.makeTame(id, clk.time);
        std::printf("tamed %d %u\n", step, id);
      }
    }
    if (step % 200 == 100) {
      int k = 0;
      for (const Creature& c : e.creatures()) {
        if (!c.tame) continue;
        const std::uint32_t id = c.id;
        std::printf("farm %d %u %d %d %d\n", step, id, e.milk(id, clk), e.shear(id, clk), e.takeEggs(id));
        if (k == 0 && step % 400 == 100) {
          e.setStay(id, true);
          e.rename(id, "  Rex the  Great  ");
        }
        if (k == 1 && step % 800 == 500) e.release(id);
        ++k;
      }
    }
    if (step % 40 == 0) {
      const double a = t * 0.7;
      DVec3 d{std::cos(a), -0.1, std::sin(a)};
      const double l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
      d = {d.x / l, d.y / l, d.z / l};
      std::uint32_t id = 0;
      double tt = 0;
      const bool hitAny = e.raycast({o.pos.x, o.pos.y + 1.6, o.pos.z}, d, 30, step % 80 == 0, id, tt);
      std::printf("ray %d %d %u %llx\n", step, int(hitAny), id, dbits(tt));
    }
    if (step % 20 == 19) std::printf("t %d %zu %d %llx\n", step, e.creatures().size(), e.tameCount(), summary(e));
  }
  printAll(e);
  // Saved and loaded.
  json::Writer w;
  e.write(w);
  std::printf("save %s\n", w.text().c_str());
  json::Document doc;
  std::string err;
  if (!doc.parse(w.text(), "life", err)) std::printf("bad save %s\n", err.c_str());
  Ecosystem e2(lib);
  e2.setSeed(seed + 1);
  e2.read(doc.root(), err);
  std::printf("loaded %s\n", err.c_str());
  printAll(e2);
  for (int step = 0; step < 60; ++step) {
    clk.time += dt;
    e2.update(dt, land, o, clk);
    e2.takeHits();
    e2.takeNotices();
  }
  std::printf("after %zu %llx\n", e2.creatures().size(), summary(e2));
  // Forgotten (a new world) and filled again: the active regions' map keeps its buckets.
  e.clear();
  for (int step = 0; step < 60; ++step) {
    clk.time += dt;
    o.pos.x += 0.2;
    e.update(dt, land, o, clk);
    e.takeHits();
    e.takeNotices();
  }
  std::printf("cleared %zu %llx\n", e.creatures().size(), summary(e));
}

static int lifeMode() {
  using namespace pb::life;
  SpeciesLibrary lib;
  std::string errors;
  if (!lib.load("data/life/species.json", errors)) {
    std::printf("%s", errors.c_str());
    return 1;
  }
  for (const SpeciesDef& d : lib.defs()) {
    Fnv h;
    for (float v : d.density) h.addf(v);
    for (float v : {d.width, d.height, d.length, d.scaleMin, d.scaleMax, d.youngChance, d.health, d.walk, d.run, d.fly,
                    d.cruise, d.turn, d.stepHeight, d.sight, d.hearing, d.personalSpace, d.attack.damage, d.attack.reach,
                    d.attack.cooldown, d.attack.windup, d.attack.venom, d.attack.knock, d.attack.toss, d.hungerHours,
                    d.butcherSeconds, d.regrowDays, d.growDays, d.milk.days, d.wool.days})
      h.addf(v);
    for (SpeciesIndex s : d.prey) h.add(s, 2);
    h.add(0xffff, 2);
    for (SpeciesIndex s : d.fears) h.add(s, 2);
    for (const SpeciesDrop& x : d.drops) {
      addStr(h, x.item);
      h.add(std::uint32_t(x.min), 4);
      h.add(std::uint32_t(x.max), 4);
    }
    for (const std::string& f : d.tameFoods) addStr(h, f);
    for (int i = 0; i < 3; ++i) h.add(d.blood[i], 1), h.add(d.color[i], 1);
    std::printf("species %s|%s|%s|%x %d %d %d %d %d %d %d %d %d %d %d|%s|%s|%s %d|%s %d|%llx\n", d.id.c_str(),
                d.name.c_str(), d.model.c_str(), d.traits, int(d.temperament), int(d.schedule), int(d.diet),
                int(d.attack.type), int(d.attack.style), int(d.kind), d.groupMin, d.groupMax, d.tameMin, d.tameMax,
                int(d.bleeds), d.warning.c_str(), d.lays.c_str(), d.milk.item.c_str(), d.milk.count, d.wool.item.c_str(),
                d.wool.count, (unsigned long long)h.h);
  }
  lifeRun(lib, 42, 1.5, 112, 140, 0, false, 3600);
  lifeRun(lib, 7, 4.0, 400, 600, 50, true, 2400);
  lifeRun(lib, 1234567, 0.2, 200, 300, 0, false, 2400);
  return 0;
}

// ---- survival ----

static survival::Rules g_rules;
static life::SpeciesLibrary g_species;

static bool loadSurvival() {
  std::string errors;
  if (!g_features.load("data/world/features.json", errors) || !g_rules.load("data/survival", g_lib, errors) ||
      !g_species.load("data/life/species.json", errors)) {
    std::printf("%s", errors.c_str());
    return false;
  }
  return true;
}

static std::string slurp(const std::string& path) {
  std::FILE* fp = std::fopen(path.c_str(), "rb");
  std::string s;
  if (!fp) return s;
  char buf[4096];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, fp)) > 0) s.append(buf, n);
  std::fclose(fp);
  return s;
}

static void addStack(Fnv& h, const survival::ItemStack& s) {
  h.add(s.item, 2);
  h.add(std::uint32_t(s.count), 4);
  h.addf(s.durability);
  h.addf(s.fresh);
}
static void addJobs(Fnv& h, const std::deque<survival::Job>& q) {
  h.add(q.size(), 4);
  for (const survival::Job& j : q) {
    h.add(j.process, 4);
    h.add(std::uint32_t(j.batches), 4);
    h.addf(j.progress);
    h.addf(j.fresh);
  }
}
static void addTray(Fnv& h, const survival::Tray& t) {
  for (const auto& [it, n] : t.items) h.add(it, 2), h.add(std::uint32_t(n), 4);
  h.add(0xffff, 2);
  for (const auto& [it, f] : t.fresh) h.add(it, 2), h.addf(f);
  h.add(0xffff, 2);
  for (const auto& [k, n] : t.parts) h.add(k.first, 4), h.add(k.second, 2), h.add(std::uint32_t(n), 4);
  h.add(0xffff, 2);
}

static unsigned long long playerHash(const survival::Player& p) {
  Fnv h;
  addV(h, p.pos);
  h.addf(p.yaw);
  h.addf(p.pitch);
  addV(h, p.spawn);
  const survival::Needs& n = p.needs;
  for (float v : {n.health, n.hunger, n.thirst, n.stamina, n.warmth}) h.addf(v);
  for (float v : n.diet) h.addf(v);
  for (const survival::ItemStack& s : p.inv.slots) addStack(h, s);
  for (const auto& [k, c] : p.inv.parts) h.add(k.first, 4), h.add(k.second, 2), h.add(std::uint32_t(c), 4);
  h.add(std::uint32_t(p.hotbar), 4);
  addJobs(h, p.handQueue);
  addTray(h, p.handOutput);
  h.add(p.dead, 1);
  for (float v : {p.poison, p.swing, p.draw, p.sick, p.tipsy, p.retch}) h.addf(v);
  addStr(h, p.killedBy);
  for (const auto& [food, f] : p.fatigue) addStr(h, food), h.addf(f);
  for (const survival::ItemStack& s : p.worn) addStack(h, s);
  h.add(p.blocking, 1);
  addV(h, p.facing);
  for (float v : p.skills) h.addf(v);
  return (unsigned long long)h.h;
}

static unsigned long long stationHash(const survival::Station& s) {
  Fnv h;
  h.add(s.id, 4);
  h.add(s.def, 2);
  h.add(s.vessel, 4);
  h.add(std::uint64_t(s.cell.x), 8);
  h.add(std::uint64_t(s.cell.y), 8);
  h.add(std::uint64_t(s.cell.z), 8);
  h.add(std::uint32_t(s.rot), 4);
  h.addf(s.fuel);
  h.add(s.lit, 1);
  addJobs(h, s.queue);
  addTray(h, s.output);
  for (const survival::ItemStack& x : s.items) addStack(h, x);
  addD(h, s.updated);
  return (unsigned long long)h.h;
}

static unsigned long long stationsHash(const survival::SurvivalWorld& w) {
  Fnv h;
  for (const survival::Station& s : w.stations()) h.add(stationHash(s), 8);
  return (unsigned long long)h.h;
}

static void printResult(const char* what, int step, const survival::Result& r) {
  std::printf("%s %d %d %s\n", what, step, int(r.ok), r.message.c_str());
}

static int slotOf(const survival::SurvivalWorld& w, const char* id) {
  const survival::ItemIndex it = g_rules.findItem(id);
  const auto& slots = w.player().inv.slots;
  for (std::size_t i = 0; i < slots.size(); ++i)
    if (slots[i].item == it && slots[i].count > 0) return int(i);
  return -1;
}

// The standing feature nearest the player (by x and z) within `r` metres, in the chunks round them.
static bool nearestFeature(const survival::SurvivalWorld& w, double r, world::Feature& out) {
  const DVec3 p = w.player().pos;
  const std::int64_t pcx = floorDiv(std::int64_t(std::floor(p.x / world::kCellM)), world::kChunkCells);
  const std::int64_t pcz = floorDiv(std::int64_t(std::floor(p.z / world::kCellM)), world::kChunkCells);
  std::vector<world::Feature> fs;
  double best = r;
  bool found = false;
  for (std::int64_t i = -1; i <= 1; ++i)
    for (std::int64_t k = -1; k <= 1; ++k) {
      fs.clear();
      w.standingFeatures(pcx + i, pcz + k, fs);
      for (const world::Feature& f : fs) {
        const double d = std::hypot(f.x - p.x, f.z - p.z);
        if (d < best) {
          best = d;
          out = f;
          found = true;
        }
      }
    }
  return found;
}

static void printSave(const std::string& dir, bool vessels) {
  for (const char* f : {"world.json", "terrain.json", "build.pbb"}) std::printf("== %s\n%s", f, slurp(dir + "/" + f).c_str());
  if (!vessels) return;
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(dir + "/vessels", ec)) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  for (const std::string& n : names) std::printf("== vessels/%s\n%s", n.c_str(), slurp(dir + "/vessels/" + n).c_str());
}

// One long scripted play: walking along a wavy line, harvesting, digging, building up terrain, crafting by hand and
// at stations, eating and drinking, tilling, with animals about or not; then saved, loaded and run on.
static void survivalRun(std::uint64_t seed, int version, survival::Difficulty diff, bool animals, int steps) {
  using namespace pb::survival;
  using world::CellPos;
  WorldInfo info;
  info.name = "Reference " + std::to_string(seed);
  info.gen.seed = seed;
  info.gen.generatorVersion = version;
  info.difficulty = diff;
  SurvivalWorld w(g_rules, g_features, info, animals ? &g_species : nullptr);
  w.startNew();
  Player& pl = w.player();
  std::printf("survival %llu v%d %d %d spawn %llx %llx %llx time %llx day %d tod %x\n", (unsigned long long)seed, version,
              int(diff), int(animals), dbits(pl.pos.x), dbits(pl.pos.y), dbits(pl.pos.z), dbits(w.time()), w.day(),
              fbits(w.timeOfDay()));
  const struct {
    const char* id;
    int n;
  } kit[] = {{"pb:fiber", 60},     {"pb:cordage", 20},  {"pb:stone", 40},   {"pb:stick", 30},       {"pb:flint", 4},
             {"pb:log", 16},       {"pb:berries", 12},  {"pb:raw_meat", 6}, {"pb:dirt", 10},        {"pb:clay", 6},
             {"pb:stone_axe", 1},  {"pb:stone_pick", 1}, {"pb:wooden_hoe", 1}, {"pb:carrot_seeds", 8}};
  for (const auto& k : kit) pl.inv.add(g_rules.findItem(k.id), k.n);
  const char* const hand[] = {"twist_cordage", "make_stone_axe",     "make_stone_pick", "knap_flint_knife",  "build_workbench",
                              "build_campfire", "make_wooden_shovel", "make_wooden_hoe", "make_stone_hammer", "whittle_sticks"};
  const float dt = 0.25f;
  const DVec3 home = pl.pos;
  for (int step = 0; step < steps; ++step) {
    const double t = step * double(dt);
    const double x = home.x + t * 0.4, z = home.z + 6 * std::sin(t * 0.03);
    const std::int64_t cx = std::int64_t(std::floor(x / world::kCellM)), cz = std::int64_t(std::floor(z / world::kCellM));
    const std::int64_t top = w.terrain().surfaceY(cx, cz);
    pl.pos = {x, double(top) * kPlateM, z};
    pl.yaw = float(t * 0.1);
    Activity act;
    act.sprinting = step % 80 < 16;
    act.working = step % 80 >= 40 && step % 80 < 56;
    act.sneaking = step % 160 >= 144;
    act.swimming = top < 0;
    if (step % 50 == 10) {
      const char* p = hand[(step / 50) % 10];
      const Result r = w.queue(0, g_rules.findProcess(p), 1 + step % 3);
      std::printf("queue %d %s %d %s\n", step, p, int(r.ok), r.message.c_str());
    }
    if (step % 200 == 140 && !pl.handQueue.empty()) printResult("cancel", step, w.cancel(0, pl.handQueue.size() - 1));
    if (step % 60 == 30) {
      world::Feature f;
      if (nearestFeature(w, 14, f)) {
        const std::int64_t fx = std::int64_t(std::floor((f.x - 1) / world::kCellM)), fz = std::int64_t(std::floor(f.z / world::kCellM));
        pl.pos = {f.x - 1, double(w.terrain().surfaceY(fx, fz)) * kPlateM, f.z};
        float secs = 0;
        const Result can = w.canHarvest(f.id, &secs);
        const Result r = w.harvest(f.id);
        std::printf("harvest %d %llu %d %d %x %s | %d %s\n", step, (unsigned long long)f.id, int(f.def), int(can.ok), fbits(secs),
                    can.message.c_str(), int(r.ok), r.message.c_str());
      }
    }
    if (step % 40 == 20) {
      const CellPos c{cx + 1, w.terrain().surfaceY(cx + 1, cz) - 1, cz};
      float secs = 0;
      std::vector<CellPos> cells;
      const bool one = step % 80 == 20;
      const Result can = w.canDig(c, Dir::PosY, one, &secs, &cells);
      const Result r = w.dig(c, Dir::PosY, one);
      std::printf("dig %d %lld %lld %lld %d %d %x %zu %s | %d %s\n", step, (long long)c.x, (long long)c.y, (long long)c.z, int(one),
                  int(can.ok), fbits(secs), cells.size(), can.message.c_str(), int(r.ok), r.message.c_str());
    }
    if (step % 90 == 45) {
      const int slot = slotOf(w, step % 180 == 45 ? "pb:dirt" : "pb:stone");
      if (slot >= 0) {
        const CellPos c{cx - 4, w.terrain().surfaceY(cx - 4, cz), cz};
        printResult("place", step, w.placeTerrain(c, slot));
      }
    }
    if (step % 100 == 55) {
      const int slot = slotOf(w, step % 200 == 55 ? "pb:berries" : "pb:raw_meat");
      if (slot >= 0) printResult("eat", step, w.consume(slot));
    }
    if (step % 120 == 60) printResult("drink", step, w.drinkWater());
    if (step % 200 == 170) {
      const std::int64_t tx = cx - 2;
      const CellPos c{tx, w.terrain().surfaceY(tx, cz) - 1, cz};
      printResult("till", step, w.till(c));
      const int seeds = slotOf(w, "pb:carrot_seeds");
      if (seeds >= 0) printResult("sow", step, w.sow(c, seeds));
    }
    if (step % 150 == 100)
      for (const char* id : {"pb:workbench", "pb:campfire"}) {
        const int slot = slotOf(w, id);
        if (slot < 0) continue;
        const std::int64_t sx = cx + (id[3] == 'w' ? 3 : 6), sz = cz + 2;
        const CellPos c{sx, w.terrain().surfaceY(sx, sz), sz};
        const int rot = (step / 150) % 4;
        const Result can = w.canPlaceStation(slot, c, rot);
        const Result r = w.placeStation(slot, c, rot);
        std::printf("station %d %s %d %s | %d %s\n", step, id, int(can.ok), can.message.c_str(), int(r.ok), r.message.c_str());
      }
    if (step % 150 == 110) {
      std::vector<std::uint32_t> ids;
      for (const Station& s : w.stations()) ids.push_back(s.id);
      for (std::uint32_t id : ids) {
        const Station* s = w.station(id);
        if (!s) continue;
        const std::string def = g_rules.station(s->def).id;
        if (def == "pb:workbench") printResult("planks", step, w.queue(id, g_rules.findProcess("split_planks"), 2));
        if (def == "pb:campfire") {
          const int fuel = slotOf(w, "pb:log");
          if (fuel >= 0) printResult("fuel", step, w.addFuel(id, fuel, 2));
          printResult("light", step, w.setLit(id, true));
          printResult("roast", step, w.queue(id, g_rules.findProcess("roast_meat"), 1));
        }
        printResult("take", step, w.takeOutput(id));
      }
      printResult("take", step, w.takeOutput(0));
    }
    if (step % 600 == 590 && !w.stations().empty()) printResult("pickup", step, w.pickUpStation(w.stations().front().id));
    w.tick(dt, act);
    for (const life::HitEvent& h : w.takeHits()) printHit("hit", h);
    for (const life::Notice& n : w.takeNotices()) std::printf("notice %u %d %s\n", n.creature, int(n.always), n.text.c_str());
    if (pl.dead) {
      std::printf("dead %d %s\n", step, pl.killedBy.c_str());
      w.respawn();
    }
    if (step % 20 == 19)
      std::printf("t %d %llx %llx %llx %zu %zu %llx\n", step, dbits(w.time()), playerHash(pl), stationsHash(w), w.stations().size(),
                  w.terrain().edits().size(), animals ? summary(*w.life()) : 0ull);
  }
  for (const Station& s : w.stations())
    std::printf("station %u %s %lld %lld %lld %d %llx\n", s.id, g_rules.station(s.def).id.c_str(), (long long)s.cell.x,
                (long long)s.cell.y, (long long)s.cell.z, s.rot, stationHash(s));
  const std::string dir = "build/ref_survival";
  std::filesystem::remove_all(dir);
  std::string errors;
  const bool saved = w.save(dir, errors);
  std::printf("saved %d %s\n", int(saved), errors.c_str());
  printSave(dir, false);
  WorldInfo info2;
  double t2 = 0;
  errors.clear();
  const bool read = SurvivalWorld::readInfo(dir, info2, &t2, errors);
  std::printf("info %d %s %llu %d %llx %s\n", int(read), info2.name.c_str(), (unsigned long long)info2.gen.seed, int(info2.difficulty),
              dbits(t2), errors.c_str());
  SurvivalWorld w2(g_rules, g_features, info2, animals ? &g_species : nullptr);
  errors.clear();
  const bool loaded = w2.load(dir, errors);
  std::printf("loaded %d %s %llx %llx %zu %llx\n", int(loaded), errors.c_str(), playerHash(w2.player()), stationsHash(w2),
              w2.terrain().edits().size(), animals ? summary(*w2.life()) : 0ull);
  for (int step = 0; step < 120; ++step) {
    w2.tick(dt, {});
    w2.takeHits();
    w2.takeNotices();
  }
  std::printf("after %llx %llx %llx %llx\n", dbits(w2.time()), playerHash(w2.player()), stationsHash(w2),
              animals ? summary(*w2.life()) : 0ull);
  std::filesystem::remove_all(dir);
}

static int survivalMode() {
  if (!loadSurvival()) return 1;
  survivalRun(2024, 5, survival::Difficulty::Normal, true, 2400);
  survivalRun(77, 4, survival::Difficulty::Demanding, true, 1600);
  survivalRun(5, 3, survival::Difficulty::Relaxed, false, 1200);
  return 0;
}

// ---- vessels in the world ----

static PartId putWorld(survival::SurvivalWorld& w, const char* id, IVec3 pos, Orientation rot = {}) {
  PartInstance p;
  p.id = w.scene().allocateId();
  p.def = g_lib.findPart(id);
  p.pos = pos;
  p.rot = rot;
  p.material = g_lib.findMaterial("pb:wood");
  PlacementOptions opt;
  opt.requireConnection = false;
  std::string why;
  if (!w.scene().addPart(p, opt, &why)) {
    std::printf("can't put %s: %s\n", id, why.c_str());
    return 0;
  }
  w.scene().takeEvents();
  return p.id;
}

static void printVessel(const char* what, int step, const survival::Vessel& v) {
  std::printf("%s %d %u %llx %llx %llx | %llx %llx %llx %llx | %llx %llx %llx | %llx %llx %llx | %x %d %d %d %llx %llx %llx\n", what,
              step, v.id, dbits(v.pos.x), dbits(v.pos.y), dbits(v.pos.z), dbits(v.rot.w), dbits(v.rot.x), dbits(v.rot.y),
              dbits(v.rot.z), dbits(v.vel.x), dbits(v.vel.y), dbits(v.vel.z), dbits(v.spin.x), dbits(v.spin.y), dbits(v.spin.z),
              fbits(v.flooded()), int(v.aground()), int(v.capsized()), int(v.anchored), dbits(v.speed()), dbits(v.heading()),
              dbits(v.submergedShare()));
}

// A boat built on the sea near a start: launched, ridden, built on, rowed, steered, sailed, anchored, saved and loaded.
static void vesselRun(std::uint64_t seed, int version, int steps) {
  using namespace pb::survival;
  using world::CellPos;
  WorldInfo info;
  info.name = "Harbour " + std::to_string(seed);
  info.gen.seed = seed;
  info.gen.generatorVersion = version;
  SurvivalWorld w(g_rules, g_features, info);
  w.startNew();
  const world::Terrain& t = w.terrain();
  auto deep = [&](std::int64_t x, std::int64_t z) { return t.column(x, z).height <= -10 && t.openWater(x, -1, z); };
  const std::int64_t sx = std::int64_t(std::floor(w.player().pos.x / world::kCellM));
  const std::int64_t sz = std::int64_t(std::floor(w.player().pos.z / world::kCellM));
  std::int64_t bx = 0, bz = 0;
  bool found = false;
  for (int r = 0; r < 400 && !found; ++r)
    for (std::int64_t i = -r; i <= r && !found; ++i)
      for (std::int64_t k = -r; k <= r && !found; ++k) {
        if (std::max(std::llabs(i), std::llabs(k)) != r) continue;
        const std::int64_t x = sx + i * 24, z = sz + k * 24;
        if (!deep(x, z)) continue;
        bool all = true;
        for (std::int64_t dx = -40; dx <= 40 && all; dx += 5)
          for (std::int64_t dz = -40; dz <= 40 && all; dz += 5) all = deep(x + dx, z + dz);
        if (all) bx = x, bz = z, found = true;
      }
  std::printf("harbour %llu v%d %d %lld %lld\n", (unsigned long long)seed, version, int(found), (long long)bx, (long long)bz);
  if (!found) return;
  const IVec3 B{bx * 10, 0, bz * 10};
  const int bw = 6, bl = 8, bricks = 3;
  const std::int64_t top = 4 + bricks * 12;
  int parts = putWorld(w, "pb:plate_6x8", B) != 0;
  for (int b = 0; b < bricks; ++b)
    for (int x = 0; x < bw; ++x)
      for (int z = 0; z < bl; ++z)
        if (x == 0 || z == 0 || x == bw - 1 || z == bl - 1) parts += putWorld(w, "pb:brick_1x1", {B.x + x * 10, 4 + b * 12, B.z + z * 10}) != 0;
  const PartId rudder = putWorld(w, "pb:rudder", {B.x + (bw / 2) * 10, top - 30, B.z - 20});
  parts += rudder != 0;
  parts += putWorld(w, "pb:oar", {B.x + (bw - 1) * 10 - 20, top - 27, B.z + (bl / 2) * 10}) != 0;
  parts += putWorld(w, "pb:oar", {B.x + 30, top - 27, B.z + (bl / 2) * 10 + 10}, Orientation::yaw(2)) != 0;
  parts += putWorld(w, "pb:anchor", {B.x + (bw - 1) * 10, top - 20, B.z + 30}) != 0;
  parts += putWorld(w, "pb:mast", {B.x + 20, 4, B.z + 60}) != 0;
  parts += putWorld(w, "pb:sail", {B.x + 20 + 5 - 32, 4 + 116 - 74, B.z + 60}) != 0;
  Player& pl = w.player();
  pl.pos = {(B.x + 45) * kTickM, 4 * kTickM, (B.z + 40) * kTickM};
  pl.inv.add(g_rules.findItem("pb:workbench"), 1);
  const PartIndex brick = g_lib.findPart("pb:brick_1x1");
  const MaterialIndex wood = g_lib.findMaterial("pb:wood");
  pl.inv.addPart(brick, wood, 4);
  printResult("canlaunch", 0, w.canLaunch(rudder));
  std::uint32_t vid = 0;
  const Result launched = w.launch(rudder, &vid);
  std::printf("launch %d %d %s %u %zu %zu\n", parts, int(launched.ok), launched.message.c_str(), vid, w.vessels().size(),
              w.scene().partCount());
  Vessel* v = w.vessel(vid);
  if (!v) return;
  const VesselStats& st = v->stats();
  std::printf("stats %llx %llx %d %d %d %d %llx\n", dbits(st.massKg), dbits(st.displacementKg), st.oars, st.sails, st.rudders,
              st.anchors, dbits(st.sailArea));
  const IVec3 o{std::int64_t(std::lround(v->pos.x / kTickM)), std::int64_t(std::lround(v->pos.y / kTickM)),
                std::int64_t(std::lround(v->pos.z / kTickM))};
  const DVec3 deck{(B.x - o.x + 45) * kTickM, (4 - o.y) * kTickM, (B.z - o.z + 40) * kTickM};
  Activity act;
  act.aboard = vid;
  bool atHelm = false;
  std::uint32_t benchId = 0;
  for (int step = 0; step < steps; ++step) {
    DVec3 feet = v->toWorld(deck);
    if (atHelm) w.helmSpot(vid, feet);
    pl.pos = feet;
    if (step == 200) {
      const int bench = slotOf(w, "pb:workbench");
      const IVec3 bl0{B.x + 10 - o.x, 4 - o.y, B.z + 10 - o.z};
      const CellPos benchCell{floorDiv(bl0.x, 10), floorDiv(bl0.y, 4), floorDiv(bl0.z, 10)};
      printResult("air", step, w.canPlaceStationOn(vid, bench, {benchCell.x, benchCell.y + 6, benchCell.z}, 1));
      printResult("bench", step, w.placeStationOn(vid, bench, benchCell, 1));
      if (!w.stations().empty()) benchId = w.stations().back().id;
    }
    if (step == 250) {
      PartInstance extra;
      extra.def = brick;
      extra.material = wood;
      extra.pos = {B.x - o.x, top - o.y, B.z + 50 - o.z};
      printResult("aboard", step, w.placePartOn(vid, extra));
      extra.pos.y += 40;
      printResult("floating", step, w.canPlacePartOn(vid, extra));
      PartId added = 0;
      for (const PartInstance& p : v->scene().parts()) added = std::max(added, p.id);
      printResult("off", step, w.dismantleFrom(vid, added));
    }
    if (step == 300) {
      printResult("helm", step, w.takeHelm(vid));
      atHelm = w.helm() == vid;
      w.steer({0, 1, false});
    }
    if (step == 460) w.steer({1, 1, false});
    if (step == 540) w.steer({-0.5f, 0, true});
    if (step == 800) w.steer({0, -1, false});
    if (step == 900) {
      w.leaveHelm();
      atHelm = false;
      printResult("anchor", step, w.toggleAnchor(vid));
    }
    if (step == 1100) printResult("right", step, w.rightVessel(vid));
    w.tick(0.05f, act);
    w.takeHits();
    w.takeNotices();
    if (step % 10 == 9) printVessel("v", step, *v);
    if (step % 100 == 50) {
      const DVec3 f = v->toWorld(deck);
      double under = 0;
      std::uint32_t which = 0;
      const bool solid = w.vesselSolid({f.x - 0.08, f.y - 0.1, f.z - 0.08}, {f.x + 0.08, f.y + 0.05, f.z + 0.08}, &under, &which);
      std::uint32_t hitV = 0;
      RayHit hit;
      const bool ray = w.raycastVessel({f.x, f.y + 1.6, f.z}, {0.6, -0.8, 0}, 8, hitV, hit);
      std::printf("solid %d %d %llx %u | %d %u %u %d %llx %llx %llx\n", step, int(solid), dbits(under), which, int(ray), hitV, hit.part,
                  int(hit.face), dbits(hit.point.x), dbits(hit.point.y), dbits(hit.point.z));
      DVec3 h;
      double rope = 0;
      const bool hawse = v->hawse(h, &rope);
      std::printf("hawse %d %d %llx %llx %llx %llx | %llx\n", step, int(hawse), dbits(h.x), dbits(h.y), dbits(h.z), dbits(rope),
                  playerHash(pl));
    }
  }
  const std::string dir = "build/ref_vessels";
  std::filesystem::remove_all(dir);
  std::string errors;
  const bool saved = w.save(dir, errors);
  std::printf("saved %d %s\n", int(saved), errors.c_str());
  printSave(dir, true);
  WorldInfo info2;
  errors.clear();
  SurvivalWorld::readInfo(dir, info2, nullptr, errors);
  SurvivalWorld w2(g_rules, g_features, info2);
  const bool loaded = w2.load(dir, errors);
  std::printf("loaded %d %s %zu\n", int(loaded), errors.c_str(), w2.vessels().size());
  if (Vessel* v2 = w2.vessel(vid)) {
    printVessel("v2", 0, *v2);
    for (int step = 0; step < 200; ++step) {
      w2.tick(0.05f, {});
      if (step % 20 == 19) printVessel("v2", step, *v2);
    }
  }
  if (benchId) printResult("pickup", 0, w.pickUpStation(benchId));
  for (const PartInstance& p : std::vector<PartInstance>(v->scene().parts())) {
    pl.pos = v->ticksToWorld({double(p.pos.x), double(p.pos.y), double(p.pos.z)});
    if (!w.dismantleFrom(vid, p.id).ok) std::printf("kept %u\n", p.id);
  }
  std::printf("gone %zu %d\n", w.vessels().size(), int(w.vessel(vid) == nullptr));
  std::filesystem::remove_all(dir);
}

static int vesselMode() {
  if (!loadSurvival()) return 1;
  vesselRun(6, 5, 1200);
  vesselRun(31, 5, 800);
  return 0;
}

// ---- the walking body ----

// A floor at y = 0, a wall from x = 3, a low step from z = 3, a ramp of steps from x = -10, and water below y = 0 over a
// bed 6 m down where x < -20.
static bool walkSolid(DVec3 lo, DVec3 hi, double* top) {
  bool hit = false;
  double t = -1e9;
  auto box = [&](DVec3 a, DVec3 b) {
    if (lo.x < b.x && a.x < hi.x && lo.y < b.y && a.y < hi.y && lo.z < b.z && a.z < hi.z) {
      hit = true;
      t = std::max(t, b.y);
    }
  };
  box({-20, -1, -50}, {50, 0, 50});
  box({-80, -7, -50}, {-20, -6, 50});
  box({3, 0, -50}, {4, 5, 50});
  box({-50, 0, 3}, {2, 0.32, 40});
  for (int i = 0; i < 6; ++i) box({-10.0 - i, 0, -10}, {-9.0 - i, 0.3 * (i + 1), -4});
  if (hit && top) *top = t;
  return hit;
}

static void printWalker(const char* what, int i, const Walker& w) {
  std::printf("%s %d %llx %llx %llx | %llx %llx %llx | %d%d%d%d%d %x %x %x %x\n", what, i, dbits(w.pos.x), dbits(w.pos.y),
              dbits(w.pos.z), dbits(w.vel.x), dbits(w.vel.y), dbits(w.vel.z), int(w.grounded), int(w.swimming), int(w.sprinting),
              int(w.sneaking), int(w.flying), fbits(w.bob), fbits(w.crouch), fbits(w.yaw), fbits(w.pitch));
}

static int walkerMode() {
  auto water = [](DVec3 p) { return p.y < 0 && p.x < -20; };
  for (int run = 0; run < 4; ++run) {
    Walker w;
    w.pos = {run * 1.5 - 4, 0.5 + run, -3.0 + run};
    if (run == 3) w.pos = {-30, -2, 0};
    for (int i = 0; i < 900; ++i) {
      WalkInput in;
      const int ph = (i / 60 + run) % 8;
      in.forward = ph == 0 || ph == 1 || ph == 4 ? 1 : ph == 5 ? -0.5 : 0;
      in.side = ph == 2 ? 1 : ph == 3 ? -1 : ph == 6 ? 0.3 : 0;
      in.jump = (i % 97) < 3 || ph == 7;
      in.sprint = ph == 1 || ph == 4;
      in.sneak = ph == 5 || (run == 3 && ph == 6);
      if (i % 50 == 0) w.look(float(i % 7) * 3 - 9, float(i % 5) * 2 - 4, 1.2f, run % 2 == 1);
      if (run == 2 && i == 300) w.setFlying(true);
      if (run == 2 && i == 600) w.setFlying(false);
      if (run == 3) {
        w.waterSurface = w.pos.x < -20 ? 0.2 * std::sin(i * 0.05) : std::numeric_limits<double>::quiet_NaN();
        w.drift = {0.3, 0, -0.2};
      }
      w.canSprint = i % 300 < 250;
      w.speedScale = i % 400 < 200 ? 1.0 : 0.8;
      const bool jumped = w.step(in, run == 1 ? 1 / 30.0f : 1 / 60.0f, walkSolid, water);
      if (jumped) std::printf("jumped %d %d\n", run, i);
      if (i % 10 == 9) printWalker("w", i, w);
    }
    const DVec3 e = w.eye(), f = w.forward(), ff = w.flatForward(), e0 = w.eye(false);
    std::printf("eye %llx %llx %llx %llx | %llx %llx %llx | %llx %llx\n", dbits(e.x), dbits(e.y), dbits(e.z), dbits(e0.y), dbits(f.x),
                dbits(f.y), dbits(f.z), dbits(ff.x), dbits(ff.z));
  }
  return 0;
}

// ---- trees, rocks and plants (render/NatureMesh: the models NatureRenderer loads and merges per chunk) ----

static int natureMode() {
  using namespace pb;
  using foundry::compat::Color;
  if (!loadSurvival()) return 1;
  // Every model file at each level of detail, loaded as NatureRenderer::init loads them.
  std::unordered_map<std::string, int> byPath;
  std::vector<std::array<nature::Arrays, 3>> lods;
  std::vector<std::array<bool, 3>> has;
  auto meshFor = [&](const std::string& rel) -> int {
    auto it = byPath.find(rel);
    if (it != byPath.end()) return it->second;
    std::array<nature::Arrays, 3> l;
    std::array<bool, 3> hs{false, false, false};
    const char* dirs[3] = {"/models/", "/models_far/", "/models_lod2/"};
    for (int k = 0; k < 3; ++k) {
      std::string p = rel;
      if (k > 0) {
        const auto at = p.find(dirs[0]);
        if (at == std::string::npos) continue;
        p.replace(at, std::strlen(dirs[0]), dirs[k]);
      }
      hs[std::size_t(k)] = nature::loadObjArrays(p, l[std::size_t(k)]);
    }
    const int id = int(lods.size());
    for (int k = 0; k < 3; ++k) {
      const nature::Arrays& a = l[std::size_t(k)];
      Fnv h;
      for (float v : a.pos) h.addf(v);
      for (float v : a.nrm) h.addf(v);
      for (std::uint8_t v : a.shade) h.add(v, 1);
      std::printf("obj %d %s %d %d %zu %zu %016" PRIx64 "\n", id, rel.c_str(), k, int(hs[std::size_t(k)]), a.pos.size() / 3,
                  a.shade.size(), h.h);
    }
    lods.push_back(std::move(l));
    has.push_back(hs);
    byPath[rel] = id;
    return id;
  };
  std::vector<std::vector<nature::Model>> models;
  for (const world::FeatureDef& d : g_features.defs()) {
    std::vector<nature::Model> ms;
    for (const world::FeatureModel& fm : d.models) ms.push_back({meshFor(fm.mesh), Color{fm.r, fm.g, fm.b, 255}, fm.leaves, fm.seasons});
    models.push_back(std::move(ms));
  }
  for (const survival::StationDef& d : g_rules.stations()) {
    for (const survival::StationModel& sm : d.models) meshFor(sm.mesh);
    for (const survival::StationModel& sm : d.modelsLit) meshFor(sm.mesh);
  }

  // How each feature's models look at every leaf stage, in every season, on a few trees.
  for (std::size_t d = 0; d < models.size(); ++d) {
    Fnv h;
    for (const nature::Model& m : models[d])
      for (int stage = 0; stage < 5; ++stage)
        for (int s = 0; s < 4; ++s)
          for (std::uint64_t id : {1ull, 77ull, 123456789ull, 0xfedcba9876543210ull}) {
            world::Feature f;
            f.id = id;
            f.leaves = world::LeafStage(stage);
            f.inSeason = std::uint8_t(1 << s);
            Color c;
            const bool there = nature::look(g_features.def(std::uint16_t(d)), m, f, c);
            h.add(there, 1);
            h.add(c.r, 1);
            h.add(c.g, 1);
            h.add(c.b, 1);
            h.add(c.a, 1);
          }
    std::printf("look %s %zu %016" PRIx64 "\n", g_features.def(std::uint16_t(d)).id.c_str(), models[d].size(), h.h);
  }

  // The chunks about two worlds' spawns merged at the middle and far distances (NatureRenderer::build), with the
  // features' looks spread over the year.
  const double chunkM = world::kChunkCells * world::kCellM;
  for (std::uint64_t seed : {12345ull, 98765ull}) {
    world::WorldSettings ws;
    ws.seed = seed;
    world::WorldGen g(ws, &g_features);
    std::int64_t sx = 0, sz = 0;
    g.findSpawn(sx, sz);
    const std::int64_t ccx = floorDiv(sx, world::kChunkCells), ccz = floorDiv(sz, world::kChunkCells);
    for (std::int64_t j = -2; j <= 2; ++j)
      for (std::int64_t i = -2; i <= 2; ++i) {
        std::vector<world::Feature> fs;
        g.features(ccx + i, ccz + j, fs);
        for (world::Feature& f : fs) {
          f.leaves = world::LeafStage((f.id >> 3) % 5);
          f.inSeason = std::uint8_t(1 << ((f.id >> 7) % 4));
        }
        const DVec3 corner{double(ccx + i) * chunkM, 0, double(ccz + j) * chunkM};
        for (int lod = 1; lod <= 2; ++lod) {
          std::vector<float> pos, nrm;
          std::vector<std::uint8_t> col;
          for (const world::Feature& f : fs) {
            if (f.def >= models.size()) continue;
            const world::FeatureDef& def = g_features.def(f.def);
            if (def.height * f.scale < 1.0f && lod == 2) continue;
            for (const nature::Model& m : models[f.def]) {
              if (m.mesh < 0) continue;
              const auto& hs = has[std::size_t(m.mesh)];
              const int k = hs[std::size_t(lod)] ? lod : lod == 1 && hs[2] ? 2 : -1;
              if (k < 0) continue;
              Color mc;
              if (!nature::look(def, m, f, mc)) continue;
              nature::append(lods[std::size_t(m.mesh)][std::size_t(k)], f, corner, mc, pos, nrm, col);
            }
          }
          Fnv h;
          for (float v : pos) h.addf(v);
          for (float v : nrm) h.addf(v);
          for (std::uint8_t v : col) h.add(v, 1);
          std::printf("merge %llu %lld %lld %d %zu %zu %016" PRIx64 "\n", (unsigned long long)seed, (long long)(ccx + i),
                      (long long)(ccz + j), lod, fs.size(), pos.size() / 9, h.h);
          if (!pos.empty())
            std::printf("  first %x %x %x %x %x %x %u %u %u\n", fbits(pos[0]), fbits(pos[1]), fbits(pos[2]), fbits(nrm[0]),
                        fbits(nrm[1]), fbits(nrm[2]), col[0], col[1], col[2]);
        }
      }
  }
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
  if (mode == "life") return lifeMode();
  if (mode == "survival") return survivalMode();
  if (mode == "vessel") return vesselMode();
  if (mode == "walker") return walkerMode();
  if (mode == "nature") return natureMode();
  std::fprintf(stderr, "usage: pbref core|world|life|survival|vessel|walker|nature\n");
  return 2;
}
