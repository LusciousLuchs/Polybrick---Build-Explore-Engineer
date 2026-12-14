// Tests for world generation and terrain (src/world). Run from the repository root.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "TestMain.hpp"
#include "editor/Placer.hpp"
#include "world/Climate.hpp"
#include "world/Noise.hpp"
#include "world/Terrain.hpp"
#include "world/TerrainMesher.hpp"
#include "world/WaterSurface.hpp"
#include "world/Waves.hpp"
#include "world/WorldGen.hpp"

using namespace pb;
using namespace pb::world;

static PartLibrary g_lib;
static FeatureLibrary g_features;

static void testFeatureData() {
  CHECK(g_features.defs().size() >= 10);
  CHECK(g_features.find("tree_broadleaf") >= 0);
  CHECK(g_features.find("copper_vein") >= 0);
  CHECK(g_features.find("tin_vein") >= 0);
  // A grid cell can hold one feature: every biome's densities must leave room for empty ground.
  for (int b = 0; b < kBiomeCount; ++b) {
    double sum = 0;
    for (const FeatureDef& d : g_features.defs()) sum += d.density[b];
    CHECK(sum < 20.0);
  }
  // Unknown biome names are reported.
  std::string errors;
  FeatureLibrary bad;
  const std::string path = "build/bad_features.json";
  if (FILE* f = std::fopen(path.c_str(), "w")) {
    std::fputs(R"({"features": [{"id": "x", "density": {"forrest": 1}}]})", f);
    std::fclose(f);
    CHECK(!bad.load(path, errors));
    CHECK(errors.find("forrest") != std::string::npos);
    std::remove(path.c_str());
  }
}

static void testDeterminism() {
  WorldSettings s;
  s.seed = 12345;
  WorldGen a(s, &g_features), b(s, &g_features);
  s.seed = 54321;
  WorldGen c(s, &g_features);
  int differ = 0;
  for (std::int64_t z = -3000; z <= 3000; z += 377)
    for (std::int64_t x = -3000; x <= 3000; x += 411) {
      const Column ca = a.column(x, z), cb = b.column(x, z), cc = c.column(x, z);
      CHECK(ca.height == cb.height && ca.surface == cb.surface && ca.biome == cb.biome);
      if (ca.height != cc.height) ++differ;
    }
  CHECK(differ > 100);  // another seed is another world
  std::vector<Feature> fa, fb;
  std::int64_t sx, sz;
  a.findSpawn(sx, sz);
  a.features(floorDiv(sx, kChunkCells), floorDiv(sz, kChunkCells), fa);
  b.features(floorDiv(sx, kChunkCells), floorDiv(sz, kChunkCells), fb);
  CHECK(fa.size() == fb.size());
  for (std::size_t i = 0; i < fa.size() && i < fb.size(); ++i)
    CHECK(fa[i].id == fb[i].id && fa[i].def == fb[i].def && fa[i].x == fb[i].x && fa[i].scale == fb[i].scale);
}

static void testBiomesAndShape() {
  // Across a few seeds, a finite 4 km world (generator version 2) has land and sea, ocean at its edges, and a spread
  // of biomes.
  std::set<int> seen;
  for (std::uint64_t seed : {1ull, 2ull, 3ull, 77ull}) {
    WorldSettings s;
    s.seed = seed;
    s.generatorVersion = 2;
    WorldGen g(s, &g_features);
    CHECK(!g.infinite() && g.halfCells() == std::int64_t(2000 / kCellM));
    const std::int64_t half = g.halfCells();
    int land = 0, total = 0, highest = -1000, lowest = 1000;
    for (std::int64_t z = -half; z <= half; z += 97)
      for (std::int64_t x = -half; x <= half; x += 97) {
        const Column c = g.column(x, z);
        seen.insert(int(c.biome));
        ++total;
        if (c.height > 0) ++land;
        highest = std::max(highest, c.height);
        lowest = std::min(lowest, c.height);
      }
    const double landFrac = double(land) / total;
    std::printf("seed %llu: land %.0f%%, heights %d..%d plates\n", (unsigned long long)seed, landFrac * 100, lowest,
                highest);
    CHECK(landFrac > 0.2 && landFrac < 0.9);
    CHECK(highest > 150);  // some hills or mountains (18 m)
    CHECK(lowest < -50);   // real ocean depth
    // The rim is ocean.
    CHECK(g.column(half, 0).biome == Biome::Ocean);
    CHECK(g.column(0, -half).biome == Biome::Ocean);
    CHECK(g.column(-half, half).height < 0);
    // Spawn is on dry, gentle land in a mild biome.
    std::int64_t sx, sz;
    g.findSpawn(sx, sz);
    const Column c = g.column(sx, sz);
    CHECK(c.height > 0);
    CHECK(c.biome != Biome::Ocean && c.biome != Biome::Arctic && c.biome != Biome::Volcanic);
  }
  std::printf("%zu of %d biomes seen\n", seen.size(), kBiomeCount);
  CHECK(seen.size() >= 9);
  CHECK(seen.count(int(Biome::Ocean)) == 1);
}

// Infinite worlds (generator version 3, 0.15.0's new worlds): no ocean ring, broad warm and cold regions instead of
// latitude, land a thousand km out as good as at the middle, and a start in whatever biome the seed gives.
static void testInfinite() {
  std::set<int> seen;
  int land = 0, total = 0, hot = 0, cold = 0;
  for (std::uint64_t seed : {1ull, 2ull, 3ull, 77ull}) {
    WorldSettings s;
    s.seed = seed;
    s.generatorVersion = 3;
    WorldGen g(s, &g_features);
    CHECK(g.infinite());
    CHECK(g.halfCells() * kCellM > 4.9e7);  // the far border, 50,000 km out: 100,000 km across
    // A 24 km square, every 120 m.
    int highest = -1000, lowest = 1000;
    for (std::int64_t z = -40000; z <= 40000; z += 400)
      for (std::int64_t x = -40000; x <= 40000; x += 400) {
        const Column c = g.column(x, z);
        seen.insert(int(c.biome));
        ++total;
        highest = std::max(highest, c.height);
        lowest = std::min(lowest, c.height);
        if (c.height <= 0) continue;
        ++land;
        const double t = g.baseTemperature((x + 0.5) * kCellM, (z + 0.5) * kCellM);
        hot += t > 21;
        cold += t < 0;
      }
    CHECK(highest > 150 && lowest < -50);
    // Coldness comes out even from 0 to 1, like latitude did.
    int q[4] = {};
    for (int i = 0; i < 2000; ++i) {
      const double c = g.coldness(i * 7919.0 - 5e6, i * 6271.0 + 3e6);
      CHECK(c >= 0 && c <= 1);
      ++q[std::min(3, int(c * 4))];
    }
    for (int k = 0; k < 4; ++k) CHECK(q[k] > 300 && q[k] < 700);
    // The edge of the old world is just more world: no ring of ocean at 2 km, 8 km or 32 km.
    int farLand = 0;
    for (double km : {2.0, 8.0, 32.0})
      for (int a = 0; a < 64; ++a) {
        const double ang = a * 6.283185307179586 / 64;
        farLand += g.column(std::int64_t(std::cos(ang) * km * 1000 / kCellM), std::int64_t(std::sin(ang) * km * 1000 / kCellM)).height > 0;
      }
    CHECK(farLand > 192 / 4);
    // A thousand km out: land and sea, hills, features, the same as anywhere.
    {
      const std::int64_t far = std::int64_t(1.0e6 / kCellM);
      int fl = 0, fh = -1000, fn = 0;
      std::set<int> fb;
      for (std::int64_t z = far; z < far + 20000; z += 400)
        for (std::int64_t x = -far; x < -far + 20000; x += 400) {
          const Column c = g.column(x, z);
          fl += c.height > 0;
          fh = std::max(fh, c.height);
          fb.insert(int(c.biome));
          ++fn;
        }
      std::vector<Feature> fs;
      for (int i = 0; i < 40 && fs.empty(); ++i) g.features(floorDiv(-far, kChunkCells) + i * 7, floorDiv(far, kChunkCells) + i * 3, fs);
      std::printf("  seed %llu, 1000 km out: land %.0f%%, highest %.1f m, %zu biomes, features %zu\n",
                  (unsigned long long)seed, 100.0 * fl / fn, fh * kPlateM, fb.size(), fs.size());
      CHECK(fl > fn / 5 && fl < fn && fh > 80 && fb.size() >= 4 && !fs.empty());
    }
  }
  const double landFrac = double(land) / total;
  std::printf("  infinite: land %.0f%%, of it %.0f%% hot and %.0f%% below freezing; %zu biomes\n", landFrac * 100,
              100.0 * hot / land, 100.0 * cold / land, seen.size());
  CHECK(landFrac > 0.4 && landFrac < 0.9);
  CHECK(hot > land / 8 && hot < land / 2);
  CHECK(cold > land / 10 && cold < land * 2 / 5);
  CHECK(seen.size() >= 12);

  // Spawn: dry, gentle land in any biome, different from seed to seed, the same for one seed.
  std::set<int> spawnBiomes;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    WorldSettings s;
    s.seed = seed;
    s.generatorVersion = 3;
    WorldGen g(s, &g_features), again(s, &g_features);
    std::int64_t x, z, x2, z2;
    g.findSpawn(x, z);
    again.findSpawn(x2, z2);
    CHECK(x == x2 && z == z2);
    const Column c = g.column(x, z);
    CHECK(c.height >= 12 && c.biome != Biome::Ocean);
    for (int d = -3; d <= 3; d += 3)
      for (int e = -3; e <= 3; e += 3) CHECK(std::abs(g.column(x + d, z + e).height - c.height) <= 2);
    CHECK(std::llabs(x) * kCellM <= 12001 && std::llabs(z) * kCellM <= 12001);
    spawnBiomes.insert(int(c.biome));
  }
  std::printf("  spawns over 30 seeds land in %zu biomes\n", spawnBiomes.size());
  CHECK(spawnBiomes.size() >= 5);
}

// Continents and biome regions (generator version 4, every new world from 0.15.1).
namespace {
// Patches of one value on a grid (8-connected), as cell counts. Cells `skip` names are in none; patches touching the
// grid's edge are left out, and so are those touching a skipped cell if `skipSpoils`.
template <class Same, class Skip>
std::vector<int> patches(int n, Same&& same, Skip&& skip, bool skipSpoils) {
  std::vector<char> seen(std::size_t(n) * n, 0);
  std::vector<int> sizes, stack;
  for (int k = 0; k < n * n; ++k) {
    if (seen[std::size_t(k)] || skip(k)) continue;
    int count = 0;
    bool whole = true;
    seen[std::size_t(k)] = 1;
    stack.assign(1, k);
    while (!stack.empty()) {
      const int q = stack.back();
      stack.pop_back();
      ++count;
      const int qi = q % n, qj = q / n;
      if (qi == 0 || qj == 0 || qi == n - 1 || qj == n - 1) whole = false;
      for (int dj = -1; dj <= 1; ++dj)
        for (int di = -1; di <= 1; ++di) {
          const int ni = qi + di, nj = qj + dj, nk = nj * n + ni;
          if ((!di && !dj) || ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
          if (skip(nk)) whole = whole && !skipSpoils;
          else if (!seen[std::size_t(nk)] && same(q, nk)) {
            seen[std::size_t(nk)] = 1;
            stack.push_back(nk);
          }
        }
    }
    if (whole) sizes.push_back(count);
  }
  std::sort(sizes.begin(), sizes.end());
  return sizes;
}
}  // namespace

// Generator version 4's continents (worlds made with 0.15.1).
static void testContinents() {
  for (std::uint64_t seed : {1ull, 7ull}) {
    WorldSettings s;
    s.generatorVersion = 4;
    s.seed = seed;
    WorldGen g(s, &g_features);
    CHECK(g.infinite());
    CHECK(g.halfCells() * kCellM > 4.9e7);  // 100,000 km across

    // Continents: over a 1200 km square, every 6 km, the land comes in a few big masses with sea between them, not
    // one web of land or a scatter of islands.
    {
      constexpr int N = 200;
      constexpr double step = 6000;
      constexpr int cellKm2 = 36;
      std::vector<char> land(N * N);
      int landCount = 0;
      for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
          double c = 0;
          g.elevationM((i - N / 2) * step, (j - N / 2) * step, &c);
          land[std::size_t(j * N + i)] = c > 0;
          landCount += c > 0;
        }
      const std::vector<int> masses = patches(N, [](int, int) { return true; }, [&](int k) { return !land[std::size_t(k)]; }, false);
      int big = 0;  // landmasses of 5000 km2 and more, whole in the square
      for (int m : masses) big += m * cellKm2 >= 5000;
      // The largest landmass, counting those cut by the edge of the square.
      int largest = 0;
      {
        std::vector<char> seen(N * N, 0);
        for (int k = 0; k < N * N; ++k) {
          if (seen[std::size_t(k)] || !land[std::size_t(k)]) continue;
          int count = 0;
          std::vector<int> st{k};
          seen[std::size_t(k)] = 1;
          while (!st.empty()) {
            const int q = st.back();
            st.pop_back();
            ++count;
            const int qi = q % N, qj = q / N;
            const int nb[4][2] = {{qi - 1, qj}, {qi + 1, qj}, {qi, qj - 1}, {qi, qj + 1}};
            for (const auto& p : nb)
              if (p[0] >= 0 && p[1] >= 0 && p[0] < N && p[1] < N && land[std::size_t(p[1] * N + p[0])] &&
                  !seen[std::size_t(p[1] * N + p[0])]) {
                seen[std::size_t(p[1] * N + p[0])] = 1;
                st.push_back(p[1] * N + p[0]);
              }
          }
          largest = std::max(largest, count);
        }
      }
      std::printf("  seed %llu, 1200 km square: land %.0f%%, %d whole landmasses over 5000 km2 (of %zu), largest %d km2\n",
                  (unsigned long long)seed, 100.0 * landCount / (N * N), big, masses.size(), largest * cellKm2);
      CHECK(landCount > N * N * 3 / 10 && landCount < N * N * 6 / 10);
      CHECK(big >= 3);                                   // separate continents
      CHECK(largest * cellKm2 >= 40000);                 // one of them at least 200 km across
      CHECK(largest < landCount * 7 / 10);               // not all one landmass
    }

    // Biome regions: around the start, a 20 km square every 50 m. Away from the sea, every patch of one biome is a
    // region or more (no scraps under a quarter of a square km), and a typical one is a couple of km across.
    std::int64_t sx, sz;
    g.findSpawn(sx, sz);
    {
      constexpr int N = 400;
      const std::int64_t step = std::int64_t(50 / kCellM);
      std::vector<std::uint8_t> bio(N * N);
      std::vector<std::int32_t> height(N * N);
      for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
          const std::int64_t x = sx + (i - N / 2) * step, z = sz + (j - N / 2) * step;
          const Column c = g.column(x, z);
          bio[std::size_t(j * N + i)] = std::uint8_t(c.biome);
          height[std::size_t(j * N + i)] = c.height;
          if (c.biome != Biome::Ocean && (i * 7 + j * 3) % 97 == 0)
            CHECK(g.region((double(x) + 0.5) * kCellM, (double(z) + 0.5) * kCellM).biome == c.biome);
        }
      const auto sea = [&](int k) { return bio[std::size_t(k)] == std::uint8_t(Biome::Ocean); };
      const std::vector<int> sizes = patches(N, [&](int a, int b) { return bio[std::size_t(a)] == bio[std::size_t(b)]; }, sea, true);
      const double km2 = 0.05 * 0.05;
      CHECK(sizes.size() >= 8);
      if (!sizes.empty()) {
        std::printf("  seed %llu: %zu inland biome patches around the start, smallest %.2f km2, median %.2f km2\n",
                    (unsigned long long)seed, sizes.size(), sizes.front() * km2, sizes[sizes.size() / 2] * km2);
        CHECK(sizes.front() * km2 >= 0.25);
        CHECK(sizes[sizes.size() / 2] * km2 >= 1.0 && sizes[sizes.size() / 2] * km2 <= 15.0);
      }
      // Where two biomes meet, the ground goes on without a step: find the very cells either side of the border.
      int borders = 0, worst = 0;
      for (int j = 0; j < N && borders < 300; j += 3)
        for (int i = 0; i + 1 < N && borders < 300; ++i) {
          const std::uint8_t a = bio[std::size_t(j * N + i)], b = bio[std::size_t(j * N + i + 1)];
          if (a == b || sea(j * N + i) || sea(j * N + i + 1)) continue;
          std::int64_t lo = sx + (i - N / 2) * step, hi = lo + step;
          const std::int64_t z = sz + (j - N / 2) * step;
          while (hi - lo > 1) {
            const std::int64_t mid = (lo + hi) / 2;
            (std::uint8_t(g.column(mid, z).biome) == a ? lo : hi) = mid;
          }
          const Column l = g.column(lo, z), r = g.column(hi, z);
          if (l.height <= 0 || r.height <= 0) continue;
          worst = std::max(worst, std::abs(l.height - r.height));
          ++borders;
        }
      std::printf("  seed %llu: %d biome borders crossed, biggest step %d plates\n", (unsigned long long)seed, borders, worst);
      CHECK(borders >= 20);
      CHECK(worst <= 4);
    }

    // A thousand km out, and near the far border: continents and seas, hills and features, as anywhere.
    for (double km : {1000.0, 49000.0}) {
      const std::int64_t far = std::int64_t(km * 1000 / kCellM);
      int fl = 0, fn = 0, fh = -1000;
      std::set<int> fb;
      std::int64_t lx = 0, lz = 0;
      for (std::int64_t z = far; z < far + 1300000; z += 26000)  // a 400 km square, every 8 km
        for (std::int64_t x = -far; x < -far + 1300000; x += 26000) {
          const Column c = g.column(x, z);
          ++fn;
          fb.insert(int(c.biome));
          if (c.height <= 0) continue;
          ++fl;
          fh = std::max(fh, c.height);
          if (c.height > 12) {
            lx = x;
            lz = z;
          }
        }
      std::vector<Feature> fs;
      for (int i = -6; i <= 6 && fs.empty(); ++i) g.features(floorDiv(lx, kChunkCells) + i, floorDiv(lz, kChunkCells), fs);
      std::printf("  seed %llu, %.0f km out: land %.0f%%, highest %.1f m, %zu biomes, %zu features by the land\n",
                  (unsigned long long)seed, km, 100.0 * fl / fn, fh * kPlateM, fb.size(), fs.size());
      CHECK(fl > fn / 10 && fl < fn && fh * kPlateM > 30 && fb.size() >= 5 && !fs.empty());
    }
  }

  // Climate: over a 200 km square, about as much hot and cold land as before, and every biome somewhere.
  {
    std::set<int> seen;
    int land = 0, hot = 0, cold = 0;
    for (std::uint64_t seed : {2ull, 3ull}) {
      WorldSettings s;
      s.generatorVersion = 4;
      s.seed = seed;
      WorldGen g(s, &g_features);
      for (std::int64_t z = -330000; z <= 330000; z += 6600)  // every 2 km
        for (std::int64_t x = -330000; x <= 330000; x += 6600) {
          const Column c = g.column(x, z);
          seen.insert(int(c.biome));
          if (c.height <= 0) continue;
          ++land;
          hot += c.temperature > 21;
          cold += c.temperature < 0;
        }
    }
    std::printf("  continents: of the land %.0f%% hot and %.0f%% below freezing; %zu biomes\n", 100.0 * hot / land,
                100.0 * cold / land, seen.size());
    CHECK(hot > land / 8 && hot < land / 2);
    CHECK(cold > land / 10 && cold < land * 2 / 5);
    CHECK(seen.size() == std::size_t(kBiomeCount));
  }

  // More or less land, as the world's setting asks.
  {
    double share[2] = {};
    for (int k = 0; k < 2; ++k) {
      WorldSettings s;
      s.generatorVersion = 4;
      s.seed = 5;
      s.landAmount = k ? 0.9f : 0.1f;
      WorldGen g(s, &g_features);
      int land = 0, n = 0;
      for (int j = 0; j < 120; ++j)
        for (int i = 0; i < 120; ++i) {
          double c = 0;
          g.elevationM((i - 60) * 5000.0, (j - 60) * 5000.0, &c);
          land += c > 0;
          ++n;
        }
      share[k] = double(land) / n;
    }
    std::printf("  land setting 0.1: %.0f%% land, 0.9: %.0f%%\n", share[0] * 100, share[1] * 100);
    CHECK(share[0] < 0.3 && share[1] > 0.6);
  }

  // The start: dry, gentle land in any biome, the same for one seed; on a continent even when the middle is sea.
  std::set<int> spawnBiomes;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    WorldSettings s;
    s.generatorVersion = 4;
    s.seed = seed;
    WorldGen g(s, &g_features), again(s, &g_features);
    std::int64_t x, z, x2, z2;
    g.findSpawn(x, z);
    again.findSpawn(x2, z2);
    CHECK(x == x2 && z == z2);
    const Column c = g.column(x, z);
    CHECK(c.height >= 12 && c.biome != Biome::Ocean);
    for (int d = -3; d <= 3; d += 3)
      for (int e = -3; e <= 3; e += 3) CHECK(std::abs(g.column(x + d, z + e).height - c.height) <= 2);
    spawnBiomes.insert(int(c.biome));
  }
  std::printf("  starts over 30 seeds land in %zu biomes\n", spawnBiomes.size());
  CHECK(spawnBiomes.size() >= 5);
}

// Generator version 5: continents with open sea between them, rivers to the sea, deltas.
static void testSeaways() {
  CHECK(kGeneratorVersion == 5);
  for (std::uint64_t seed : {1ull, 7ull}) {
    WorldSettings s;
    s.seed = seed;
    WorldGen g(s, &g_features);
    CHECK(g.settings().generatorVersion == 5 && g.infinite());

    // Over a 2400 km square, every 12 km: continents and islands of many sizes, with sea between them, and the sea all
    // one (every landmass can be sailed round, and to from anywhere).
    constexpr int N = 200;
    constexpr double step = 12000;
    constexpr int cellKm2 = 144;
    std::vector<char> land(N * N);
    int landCount = 0;
    for (int j = 0; j < N; ++j)
      for (int i = 0; i < N; ++i) {
        double c = 0;
        g.elevationM((i - N / 2) * step, (j - N / 2) * step, &c);
        land[std::size_t(j * N + i)] = c > 0;
        landCount += c > 0;
      }
    const std::vector<int> masses = patches(N, [](int, int) { return true; }, [&](int k) { return !land[std::size_t(k)]; }, false);
    int big = 0;
    for (int m : masses) big += m * cellKm2 >= 5000;
    const int largest = masses.empty() ? 0 : masses.back();
    // The open sea: flooded from the square's edge.
    std::vector<char> open(N * N, 0);
    {
      std::vector<int> st;
      for (int k = 0; k < N; ++k)
        for (int e : {k, (N - 1) * N + k, k * N, k * N + N - 1})
          if (!land[std::size_t(e)] && !open[std::size_t(e)]) {
            open[std::size_t(e)] = 1;
            st.push_back(e);
          }
      while (!st.empty()) {
        const int q = st.back();
        st.pop_back();
        const int qi = q % N, qj = q / N;
        const int nb[4][2] = {{qi - 1, qj}, {qi + 1, qj}, {qi, qj - 1}, {qi, qj + 1}};
        for (const auto& p : nb) {
          if (p[0] < 0 || p[1] < 0 || p[0] >= N || p[1] >= N) continue;
          const std::size_t r = std::size_t(p[1] * N + p[0]);
          if (!land[r] && !open[r]) {
            open[r] = 1;
            st.push_back(int(r));
          }
        }
      }
    }
    // Every landmass of any size touches the open sea.
    int landlocked = 0, checked = 0;
    {
      std::vector<char> seen(N * N, 0);
      for (int k = 0; k < N * N; ++k) {
        if (seen[std::size_t(k)] || !land[std::size_t(k)]) continue;
        bool coast = false;
        int count = 0;
        std::vector<int> st{k};
        seen[std::size_t(k)] = 1;
        while (!st.empty()) {
          const int q = st.back();
          st.pop_back();
          ++count;
          const int qi = q % N, qj = q / N;
          for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
              const int ni = qi + di, nj = qj + dj;
              if (ni < 0 || nj < 0 || ni >= N || nj >= N) continue;
              const std::size_t r = std::size_t(nj * N + ni);
              if (open[r] && (!di || !dj)) coast = true;
              if (land[r] && !seen[r]) {
                seen[r] = 1;
                st.push_back(int(r));
              }
            }
        }
        if (count * cellKm2 >= 5000) {
          ++checked;
          landlocked += !coast;
        }
      }
    }
    std::printf("  seed %llu, 2400 km square: land %.0f%%, %d whole landmasses over 5000 km2, largest %d km2; %d of %d "
                "big landmasses on the open sea\n",
                (unsigned long long)seed, 100.0 * landCount / (N * N), big, largest * cellKm2, checked - landlocked,
                checked);
    CHECK(landCount > N * N / 5 && landCount < N * N * 45 / 100);
    CHECK(big >= 12);
    CHECK(largest * cellKm2 >= 60000 && largest < landCount * 3 / 10);
    CHECK(landlocked == 0);

    // Where two continents come close, a strait parts them: wherever the land field says "between two continents",
    // it is open water a boat can sail.
    int straits = 0;
    for (int k = 0; k < 4000 && straits < 40; ++k) {
      const double x = (std::fmod(k * 7919.0, 2400.0) - 1200.0) * 1000.0, z = (std::fmod(k * 6271.0, 2400.0) - 1200.0) * 1000.0;
      if (g.plateEdge(x, z) > -1000) continue;
      ++straits;
      const Column c = g.column(std::int64_t(std::floor(x / kCellM)), std::int64_t(std::floor(z / kCellM)));
      CHECK(c.height <= -10);  // more than a metre of water
    }
    std::printf("  seed %llu: %d points in straits, all open water\n", (unsigned long long)seed, straits);
    CHECK(straits >= 5);

    // Rivers: around the start, follow some downstream; each stays water a boat could float on (sea level, not dry)
    // all the way to the sea.
    std::int64_t sx, sz;
    g.findSpawn(sx, sz);
    int followed = 0, deltas = 0, lakes = 0;
    std::vector<std::pair<double, double>> starts;
    for (int k = 0; k < 4000 && followed < 6; ++k) {
      double x = sx * kCellM + (std::fmod(k * 7919.0, 300.0) - 150.0) * 1000.0;
      double z = sz * kCellM + (std::fmod(k * 6271.0, 300.0) - 150.0) * 1000.0;
      WorldGen::River r = g.river(x, z);
      if (r.width < 12 || r.bank > 2000) continue;
      // Step onto the river: across the bank, towards the water.
      for (int t = 0; t < 400 && r.bank > -0.3 * r.width; ++t) {
        double best = r.bank, bx = x, bz = z;
        for (int a = 0; a < 8; ++a) {
          const double ang = a * 0.7853981633974483, d = std::max(5.0, std::min(200.0, r.bank * 0.5 + 5));
          const WorldGen::River q = g.river(x + std::cos(ang) * d, z + std::sin(ang) * d);
          if (q.bank < best) {
            best = q.bank;
            bx = x + std::cos(ang) * d;
            bz = z + std::sin(ang) * d;
          }
        }
        if (bx == x && bz == z) break;
        x = bx;
        z = bz;
        r = g.river(x, z);
      }
      if (r.bank > -0.3 * r.width) continue;
      {
        double c0 = 0;
        g.elevationM(x, z, &c0);
        if (c0 < 0.05) continue;  // inland: a couple of km from the sea and more
        bool again = false;
        for (const auto& p : starts) again = again || std::hypot(p.first - x, p.second - z) < 3000;
        if (again) continue;
        starts.push_back({x, z});
      }
      ++followed;
      const double x0 = x, z0 = z;
      bool reached = false, dry = false, lake = false;
      double travelled = 0, maxDelta = 0, widest = r.width;
      while (travelled < 600000) {
        const double stepM = std::max(4.0, 0.25 * r.width);
        const double nx = x + r.flowX * stepM, nz = z + r.flowZ * stepM;
        // Keep to the middle: of a few points across the stream, the one deepest in it.
        const double px = -r.flowZ, pz = r.flowX;
        double best = 1e9, bx = nx, bz = nz;
        for (int a = -3; a <= 3; ++a) {
          const double ox = nx + px * a * 0.12 * r.width, oz = nz + pz * a * 0.12 * r.width;
          const double b = g.river(ox, oz).bank;
          if (b < best) {
            best = b;
            bx = ox;
            bz = oz;
          }
        }
        x = bx;
        z = bz;
        travelled += stepM;
        double c = 0;
        const double e = g.elevationM(x, z, &c);
        (void)e;
        r = g.river(x, z);
        widest = std::max(widest, r.width);
        maxDelta = std::max(maxDelta, r.delta);
        const Column col = g.column(std::int64_t(std::floor(x / kCellM)), std::int64_t(std::floor(z / kCellM)));
        if (col.height >= 0) {
          dry = true;
          std::printf("  seed %llu: dry at %.0f, %.0f m (river %.0f m wide, bank %.1f)\n", (unsigned long long)seed, x, z,
                      r.width, r.bank);
          break;
        }
        if (c < 0 && e < -1.5 && col.height <= -8 && r.delta < 0.5) {  // out at sea, a metre deep and more
          reached = true;
          break;
        }
        if (r.flowX == 0 && r.flowZ == 0 && r.bank < 0) {  // a lake in a hollow, the river's end
          lake = true;
          break;
        }
      }
      std::printf("  seed %llu: a river from %.0f, %.0f m followed %.1f km to %s, widening to %.0f m%s\n",
                  (unsigned long long)seed, x0, z0, travelled / 1000,
                  reached ? "the sea" : lake ? "a lake" : "nowhere", widest, maxDelta > 0.5 ? ", through a delta" : "");
      CHECK((reached || lake) && !dry);
      lakes += lake;
      deltas += maxDelta > 0.5;
    }
    CHECK(followed >= 4);
    CHECK(deltas >= 1);
    CHECK(lakes <= 1);  // a few end in lakes; most reach the sea

    // The start: dry, gentle land.
    const Column c = g.column(sx, sz);
    CHECK(c.height >= 12 && c.biome != Biome::Ocean);
    CHECK(g.river(sx * kCellM, sz * kCellM).bank > 0);
  }

  // Climate over a 1000 km square of land: hot and cold places, but they don't sit side by side; every biome somewhere.
  {
    std::set<int> seen;
    int land = 0, hot = 0, cold = 0, clash = 0;
    for (std::uint64_t seed : {2ull, 3ull}) {
      WorldSettings s;
      s.seed = seed;
      WorldGen g(s, &g_features);
      for (std::int64_t z = -1660000; z <= 1660000; z += 33000)  // every 10 km
        for (std::int64_t x = -1660000; x <= 1660000; x += 33000) {
          const Column c = g.column(x, z);
          seen.insert(int(c.biome));
          if (c.height <= 0) continue;
          ++land;
          hot += c.temperature > 21;
          cold += c.temperature < 0;
          // Ten km on: never desert to ice.
          const Column n = g.column(x + 33000, z);
          if (n.height > 0 && ((c.biome == Biome::Desert && n.biome == Biome::Arctic) ||
                               (c.biome == Biome::Arctic && n.biome == Biome::Desert)))
            ++clash;
        }
    }
    std::printf("  seaways: of the land %.0f%% hot and %.0f%% below freezing; %zu biomes; %d desert-to-ice neighbours\n",
                100.0 * hot / land, 100.0 * cold / land, seen.size(), clash);
    CHECK(hot > land / 8 && hot < land / 2);
    CHECK(cold > land / 10 && cold < land * 2 / 5);
    CHECK(seen.size() == std::size_t(kBiomeCount));
    CHECK(clash == 0);
  }

  // More or less land, as the world's setting asks.
  {
    double share[2] = {};
    for (int k = 0; k < 2; ++k) {
      WorldSettings s;
      s.seed = 5;
      s.landAmount = k ? 0.9f : 0.1f;
      WorldGen g(s, &g_features);
      int land = 0, n = 0;
      for (int j = 0; j < 120; ++j)
        for (int i = 0; i < 120; ++i) {
          double c = 0;
          g.elevationM((i - 60) * 20000.0, (j - 60) * 20000.0, &c);
          land += c > 0;
          ++n;
        }
      share[k] = double(land) / n;
    }
    std::printf("  seaways: land setting 0.1: %.0f%% land, 0.9: %.0f%%\n", share[0] * 100, share[1] * 100);
    CHECK(share[0] < 0.2 && share[1] > 0.4);
  }

  // Starts over many seeds: dry, gentle land in many biomes.
  std::set<int> spawnBiomes;
  for (std::uint64_t seed = 1; seed <= 30; ++seed) {
    WorldSettings s;
    s.seed = seed;
    WorldGen g(s, &g_features);
    std::int64_t x, z;
    g.findSpawn(x, z);
    const Column c = g.column(x, z);
    CHECK(c.height >= 12 && c.biome != Biome::Ocean);
    for (int d = -3; d <= 3; d += 3)
      for (int e = -3; e <= 3; e += 3) CHECK(std::abs(g.column(x + d, z + e).height - c.height) <= 2);
    spawnBiomes.insert(int(c.biome));
  }
  std::printf("  seaways: starts over 30 seeds land in %zu biomes\n", spawnBiomes.size());
  CHECK(spawnBiomes.size() >= 5);
}

static void testFeatures() {
  WorldSettings s;
  s.seed = 9;
  WorldGen g(s, &g_features);
  std::int64_t sx, sz;
  g.findSpawn(sx, sz);
  // A patch of world around spawn has things to gather, all standing on dry ground.
  std::vector<Feature> fs;
  const std::int64_t cx = floorDiv(sx, kChunkCells), cz = floorDiv(sz, kChunkCells);
  for (std::int64_t i = -3; i <= 3; ++i)
    for (std::int64_t k = -3; k <= 3; ++k) g.features(cx + i, cz + k, fs);
  std::printf("%zu features near spawn\n", fs.size());
  CHECK(fs.size() > 50);
  std::set<std::uint64_t> ids;
  for (const Feature& f : fs) {
    ids.insert(f.id);
    const FeatureDef& d = g_features.def(f.def);
    const Column c = g.column(std::int64_t(std::floor(f.x / kCellM)), std::int64_t(std::floor(f.z / kCellM)));
    CHECK(d.onWater || c.height > 0);
    CHECK(std::abs(f.y - std::max(c.height, 0) * kPlateM) < 1e-9);
    CHECK(f.scale >= d.scaleMin && f.scale <= d.scaleMax);
    CHECK(f.biome == c.biome && f.temperature == c.temperature);  // its climate travels with it
  }
  CHECK(ids.size() == fs.size());  // ids are unique
  // Abundance: no vegetation leaves only minerals.
  s.vegetation = 0;
  WorldGen bare(s, &g_features);
  std::vector<Feature> fb;
  for (std::int64_t i = -3; i <= 3; ++i)
    for (std::int64_t k = -3; k <= 3; ++k) bare.features(cx + i, cz + k, fb);
  for (const Feature& f : fb) CHECK(g_features.def(f.def).mineral);
}

// Reading the ground without making chunks (0.16.2): a column from an unmade chunk comes from the generator and
// leaves nothing cached, and the noise's gradient cache never changes a number, whatever it holds and on any thread.
static void testLoading() {
  WorldSettings s;
  s.seed = 7;
  WorldGen g(s, &g_features);
  Terrain t(g);
  std::int64_t sx, sz;
  g.findSpawn(sx, sz);
  auto same = [](const Column& a, const Column& b) {
    return a.height == b.height && a.surface == b.surface && a.sub == b.sub && a.subDepth == b.subDepth &&
           a.biome == b.biome && a.temperature == b.temperature && a.moisture == b.moisture;
  };
  bool allSame = true;
  for (int i = 0; i < 64; ++i) allSame = allSame && same(t.column(sx + i * 37, sz - i * 11), g.column(sx + i * 37, sz - i * 11));
  CHECK(allSame);
  CHECK(t.cachedChunks() == 0);  // nothing made
  const std::int64_t cx = floorDiv(sx, kChunkCells), cz = floorDiv(sz, kChunkCells);
  CHECK(!t.cachedChunk(cx, cz));
  t.chunk(cx, cz);
  CHECK(t.cachedChunk(cx, cz) != nullptr && t.cachedChunks() == 1);
  allSame = true;
  for (int i = 0; i < kChunkCells; ++i)
    allSame = allSame && same(t.column(cx * kChunkCells + i, cz * kChunkCells + (i * 7) % kChunkCells),
                              g.column(cx * kChunkCells + i, cz * kChunkCells + (i * 7) % kChunkCells));
  CHECK(allSame);

  // Noise: the same values with the cache cold, warm, churned, and on other threads.
  std::vector<double> pts;
  for (int i = 0; i < 2000; ++i) pts.push_back(noise::fbm(7, 4242, i * 0.731, -i * 0.377, 5));
  for (int i = 0; i < 200000; ++i) noise::gradient(7, 99, i * 0.61, i * 1.37);  // push everything out
  bool stable = true;
  for (int i = 0; i < 2000; ++i) stable = stable && pts[std::size_t(i)] == noise::fbm(7, 4242, i * 0.731, -i * 0.377, 5);
  CHECK(stable);
  std::vector<double> other(pts.size());
  std::thread th([&] {
    for (int i = 0; i < 2000; ++i) other[std::size_t(i)] = noise::fbm(7, 4242, i * 0.731, -i * 0.377, 5);
  });
  th.join();
  CHECK(other == pts);
  // Exactly the formula without a cache, at a lattice corner's neighbourhood.
  const double x = 12.25, z = -3.5;
  const double fx = std::floor(x), fz = std::floor(z), dx = x - fx, dz = z - fz;
  auto grad = [&](std::int64_t gx, std::int64_t gz, double px, double pz) {
    const double a = noise::unit(noise::hash(1, 2, gx, gz)) * 6.283185307179586;
    return std::cos(a) * px + std::sin(a) * pz;
  };
  const std::int64_t ix = std::int64_t(fx), iz = std::int64_t(fz);
  const double n00 = grad(ix, iz, dx, dz), n10 = grad(ix + 1, iz, dx - 1, dz);
  const double n01 = grad(ix, iz + 1, dx, dz - 1), n11 = grad(ix + 1, iz + 1, dx - 1, dz - 1);
  const double u = noise::fade(dx), v = noise::fade(dz);
  const double a = n00 + (n10 - n00) * u, b = n01 + (n11 - n01) * u;
  CHECK(noise::gradient(1, 2, x, z) == (a + (b - a) * v) * 1.41421356);
  CHECK(noise::gradient(1, 2, x, z) == (a + (b - a) * v) * 1.41421356);  // and again, from the cache
}

static void testTerrainCells() {
  // Cell keys survive negative coordinates, and with their chunk's key they work anywhere in a 100,000 km world.
  for (CellPos c : {CellPos{0, 0, 0}, CellPos{-1, -1, -1}, CellPos{123456, -300, -654321}, CellPos{-8000000, 32000, 7},
                    CellPos{166666666, 40, -166666666}, CellPos{-166666667, -2000, 9000001}, CellPos{8388608, 0, -8388609}})
    CHECK(cellFromKey(chunkKey(floorDiv(c.x, kChunkCells), floorDiv(c.z, kChunkCells)), cellKey(c.x, c.y, c.z)) == c);

  WorldSettings s;
  s.seed = 4;
  WorldGen g(s, &g_features);
  Terrain t(g);
  std::int64_t x, z;
  g.findSpawn(x, z);
  const Column c = g.column(x, z);
  CHECK(t.column(x, z).height == c.height);
  CHECK(t.surfaceY(x, z) == c.height);
  CHECK(t.solid(x, c.height - 1, z) && !t.solid(x, c.height, z));
  CHECK(t.cell(x, c.height - 1, z) == c.surface);
  CHECK(t.cell(x, c.height - 40, z) == Mat::Stone);

  // Dig the top two cells, then place one back.
  const std::int64_t ccx = floorDiv(x, kChunkCells), ccz = floorDiv(z, kChunkCells);
  const std::uint32_t v0 = t.chunkVersion(ccx, ccz);
  t.setCell(x, c.height - 1, z, Mat::Air);
  t.setCell(x, c.height - 2, z, Mat::Air);
  CHECK(t.surfaceY(x, z) == c.height - 2);
  CHECK(t.chunkVersion(ccx, ccz) > v0);
  t.setCell(x, c.height + 3, z, Mat::Stone);  // a floating block placed by the player
  CHECK(t.surfaceY(x, z) == c.height + 4);
  t.setCell(x, c.height + 3, z, Mat::Air);
  CHECK(t.surfaceY(x, z) == c.height - 2);
  // Putting the generated material back removes the edit.
  t.setCell(x, c.height - 1, z, c.surface);
  t.setCell(x, c.height - 2, z, c.materialAt(c.height - 2));
  CHECK(t.chunkEdits(ccx, ccz).empty());
  CHECK(t.surfaceY(x, z) == c.height);
  // An edit at a chunk's edge also changes its neighbour (it shows that cell's side).
  const std::int64_t ex = ccx * kChunkCells;
  const std::uint32_t nv = t.chunkVersion(ccx - 1, ccz);
  t.setCell(ex, t.column(ex, z).height - 1, z, Mat::Air);
  CHECK(t.chunkVersion(ccx - 1, ccz) > nv);
}

static void testTerrainAsGround() {
  WorldSettings s;
  s.seed = 4;
  WorldGen g(s, &g_features);
  Terrain t(g);
  std::int64_t x, z;
  g.findSpawn(x, z);
  const std::int64_t h = t.surfaceY(x, z);
  const IVec3 stud{x * 10 + 5, h * 4, z * 10 + 5};
  CHECK(t.studAt(stud));
  CHECK(!t.studAt(stud + IVec3{0, 4, 0}));
  CHECK(!t.studAt(stud + IVec3{1, 0, 0}));
  // A box resting on the top is clear; one plate lower, it is inside the ground.
  const TickBox on{{x * 10, h * 4, z * 10}, {x * 10 + 10, h * 4 + 12, z * 10 + 10}};
  CHECK(!t.intersects(on));
  CHECK(t.intersects({on.min - IVec3{0, 4, 0}, on.max - IVec3{0, 4, 0}}));
  // studsNear finds the stud under a box sitting on it.
  int found = 0;
  t.studsNear(on, [&](IVec3 p) { found += p == stud; });
  CHECK(found == 1);

  // Looking straight down from above, the ray hits the top of the column.
  double hitT = 0;
  Dir face = Dir::NegY;
  CellPos cell;
  const DVec3 o{double(x * 10 + 5), double(h * 4 + 100), double(z * 10 + 5)};
  CHECK(t.raycastCell(o, {0, -1, 0}, 1e6, hitT, face, cell));
  CHECK(face == Dir::PosY);
  CHECK(std::abs(hitT - 100) < 1e-6);
  CHECK(cell == (CellPos{x, h - 1, z}));
  // A slanted ray lands on a surface: open just before the hit, solid just after.
  const DVec3 d{0.6, -0.5, 0.62};
  const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
  const DVec3 dn{d.x / len, d.y / len, d.z / len};
  const DVec3 o2{double(x * 10), double(h * 4 + 60), double(z * 10)};
  const bool hitSlant = t.raycast(o2, dn, 1e6, hitT, face);
  CHECK(hitSlant);
  if (hitSlant) {
    auto solidAt = [&](double tt) {
      const DVec3 p{o2.x + dn.x * tt, o2.y + dn.y * tt, o2.z + dn.z * tt};
      return t.solid(floorDiv(std::int64_t(std::floor(p.x)), 10), floorDiv(std::int64_t(std::floor(p.y)), 4),
                     floorDiv(std::int64_t(std::floor(p.z)), 10));
    };
    CHECK(!solidAt(hitT - 0.01));
    CHECK(solidAt(hitT + 0.01));
  }
}

static void testBuildingOnTerrain() {
  WorldSettings s;
  s.seed = 4;
  WorldGen g(s, &g_features);
  Terrain t(g);
  Scene scene(g_lib);
  scene.setGround(&t);
  std::int64_t x, z;
  g.findSpawn(x, z);
  const std::int64_t h = t.surfaceY(x, z);

  // Point at the ground at spawn and place a 2x4 brick: it lands on the terrain's studs.
  HeldGroup grp;
  grp.parts.push_back({0, g_lib.findPart("pb:brick_2x4"), 0, {0, 0, 0}, {}, 0, 0, 0});
  grp.normalize(g_lib);
  RayHit hit;
  hit.part = kGround;
  hit.face = Dir::PosY;
  hit.point = {double(x * 10 + 5), double(h * 4), double(z * 10 + 5)};
  const PlacementTry tr = findPlacement(scene, grp, hit, {});
  CHECK(tr.valid);
  if (tr.valid) {
    for (PartInstance p : placedParts(grp, tr.offset)) {
      p.id = scene.allocateId();
      CHECK(scene.addPart(p, {}));
      // It rests on the ground near spawn (the terrain may step under its footprint).
      CHECK(std::llabs(p.pos.y - h * 4) <= 12);
    }
  }
  // A brick sunk into the ground is refused.
  PartInstance sunk{scene.allocateId(), g_lib.findPart("pb:brick_1x1"), 0, {x * 10 + 40, h * 4 - 8, z * 10 + 40},
                    {}, 0, 0, 0};
  CHECK(!scene.addPart(sunk, {}));
  // The scene's raycast sees the terrain.
  RayHit rh;
  CHECK(scene.raycast({double(x * 10 + 5), double(h * 4 + 400), double(z * 10 + 5)}, {0, -1, 0}, rh));
  CHECK(rh.point.y >= double(h * 4) - 1e-6);
}

// Area of upward faces in a mesh list, in square metres.
static double upArea(const MeshArrays& m) {
  double a = 0;
  for (std::size_t i = 0; i + 8 < m.pos.size(); i += 9) {
    if (m.nrm[i + 1] < 0.5f) continue;
    const double ax = m.pos[i + 3] - m.pos[i], az = m.pos[i + 5] - m.pos[i + 2];
    const double bx = m.pos[i + 6] - m.pos[i], bz = m.pos[i + 8] - m.pos[i + 2];
    a += std::abs(ax * bz - az * bx) * 0.5;
  }
  return a;
}

static void testMesher() {
  WorldSettings s;
  s.seed = 4;
  WorldGen g(s, &g_features);
  Terrain t(g);
  std::int64_t x, z;
  g.findSpawn(x, z);
  const std::int64_t cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
  const double chunkArea = double(kChunkCells * kChunkCells) * kCellM * kCellM;
  for (int lod = 0; lod <= 2; ++lod) {
    ChunkMesh m;
    meshChunk(t, cx, cz, lod, snapshotEdits(t, cx, cz), m);
    // The tops cover the chunk exactly once (no overhangs here).
    CHECK(std::abs(upArea(m.mesh) - chunkArea) < 1e-3);
    // Every vertex has a colour.
    CHECK(m.mesh.col.size() == m.mesh.pos.size() / 3 * 4);
    CHECK(m.triangles() > 0);
    // Winding faces outward: the cross product of each triangle agrees with its normal.
    bool wound = true;
    {
      const MeshArrays& a = m.mesh;
      {
        for (std::size_t i = 0; i + 8 < a.pos.size(); i += 9) {
          const float ux = a.pos[i + 3] - a.pos[i], uy = a.pos[i + 4] - a.pos[i + 1], uz = a.pos[i + 5] - a.pos[i + 2];
          const float vx = a.pos[i + 6] - a.pos[i], vy = a.pos[i + 7] - a.pos[i + 1], vz = a.pos[i + 8] - a.pos[i + 2];
          const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
          if (nx * a.nrm[i] + ny * a.nrm[i + 1] + nz * a.nrm[i + 2] <= 0) wound = false;
        }
      }
    }
    CHECK(wound);
    std::printf("lod %d: %zu triangles\n", lod, m.triangles());
  }
  // Dig a pit and tunnel under the surface: the tops still cover the chunk, and the pit shows walls.
  ChunkMesh before;
  meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), before);
  const std::int64_t mx = cx * kChunkCells + 10, mz = cz * kChunkCells + 10;
  const std::int64_t h = t.surfaceY(mx, mz);
  for (std::int64_t y = h - 4; y < h; ++y) t.setCell(mx, y, mz, Mat::Air);
  t.setCell(mx + 1, h - 3, mz, Mat::Air);  // a side tunnel: leaves an overhang
  ChunkMesh after;
  meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), after);
  auto sides = [](const MeshArrays& a) {
    std::size_t n = 0;
    for (std::size_t i = 1; i < a.nrm.size(); i += 9) n += std::abs(a.nrm[i]) < 0.5f ? 1 : 0;
    return n;
  };
  const std::size_t sidesBefore = sides(before.mesh), sidesAfter = sides(after.mesh);
  CHECK(sidesAfter > sidesBefore);
  // The overhang adds one extra top (the tunnel floor) under the column above it.
  CHECK(std::abs(upArea(after.mesh) - (chunkArea + kCellM * kCellM)) < 1e-3);
}

// Real-world hills (generator version 2): the patches load, new worlds use them, old worlds don't change.
static void testRealHills() {
  const TopoLibrary& topo = g_features.topo();
  CHECK(topo.patches().size() >= 12);
  for (int f = 0; f < kTopoFamilies; ++f) CHECK(!topo.family(TopoFamily(f)).empty());
  for (const TopoPatch& p : topo.patches()) {
    CHECK(p.size == 256 && p.h.size() == 256u * 256u);
    CHECK(p.highM > p.lowM);
    const double a = p.sample(10.3, 200.7);
    CHECK(a >= 0 && a <= 1);
  }
  // Land relief over a square of a 4 km world: v2 is hillier; "Hills 0" flattens it again.
  auto relief = [](int version, float hills, double* meanOut) {
    WorldSettings s;
    s.seed = 7;
    s.generatorVersion = version;
    s.hills = hills;
    WorldGen g(s, &g_features);
    // Mean height, and how much the ground rises or falls from one sample to the next, 12 m on (land only).
    double sum = 0, rise = 0;
    int n = 0;
    for (int i = -60; i <= 60; ++i)
      for (int j = -60; j <= 60; ++j) {
        const Column c = g.column(std::int64_t(i * 40), std::int64_t(j * 40));  // every 12 m over 1.45 km
        const Column e = g.column(std::int64_t(i * 40 + 40), std::int64_t(j * 40));
        if (c.height <= 0 || e.height <= 0) continue;
        sum += c.height * kPlateM;
        rise += std::abs(e.height - c.height) * kPlateM;
        ++n;
      }
    if (meanOut) *meanOut = sum / std::max(1, n);
    return rise / std::max(1, n);
  };
  double m1 = 0, m2 = 0;
  const double r1 = relief(1, 1, &m1), r2 = relief(2, 1, &m2), flat = relief(2, 0, nullptr);
  std::printf("  rise per 12 m: v1 %.2f m (mean height %.1f), v2 %.2f m (mean %.1f), v2 with no hills %.2f m\n", r1, m1, r2, m2, flat);
  CHECK(r2 > r1 * 1.2);
  CHECK(m2 > m1 + 3);
  CHECK(flat < r2 * 0.8);
  // The same answer every time, from any thread's cache.
  {
    WorldSettings s;
    s.seed = 99;
    WorldGen a(s, &g_features), b(s, &g_features);
    bool same = true;
    for (int i = 0; i < 400; ++i) same &= a.column(i * 97 - 2000, i * 61 - 9000).height == b.column(i * 97 - 2000, i * 61 - 9000).height;
    CHECK(same);
    CHECK(a.topoAt(300, 200) == b.topoAt(300, 200));
  }
  // Version 1 worlds keep exactly their terrain: no patches in their sums.
  {
    WorldSettings s1;
    s1.seed = 7;
    s1.generatorVersion = 1;
    FeatureLibrary none;  // no topo folder
    WorldGen withTopo(s1, &g_features), without(s1, &none);
    bool same = true;
    for (int i = 0; i < 400; ++i) same &= withTopo.column(i * 31, -i * 17).height == without.column(i * 31, -i * 17).height;
    CHECK(same);
    CHECK(withTopo.topoAt(0, 0) == nullptr);
  }
}

// Seasons by biome, where snow lies, how leaves change, and snow on meshed tops.
static void testClimate() {
  CHECK(std::abs(seasonCurve(0.3125) - 1) < 1e-5f && std::abs(seasonCurve(0.8125) + 1) < 1e-5f);
  CHECK(seasonCurve(0.0) < 0 && seasonCurve(0.5) > 0);
  CHECK(seasonalSwing(Biome::Taiga) > seasonalSwing(Biome::TemperateForest));
  CHECK(seasonalSwing(Biome::TemperateForest) > seasonalSwing(Biome::Savannah));
  CHECK(tropical(Biome::Jungle) && tropical(Biome::TropicalCoast) && !tropical(Biome::Savannah) && !tropical(Biome::Taiga));
  // The savannah's dry season browns its grass however warm it is.
  CHECK(leafStage(Foliage::Withers, Biome::Savannah, 26, 3) == LeafStage::Bare);
  CHECK(leafStage(Foliage::Withers, Biome::Savannah, 26, 1) == LeafStage::Green);
  Column taiga;
  taiga.biome = Biome::Taiga;
  taiga.temperature = 3;
  taiga.height = 40;
  CHECK(snowChance(taiga, 0.8125) == 1 && snowChance(taiga, 0.3125) == 0);
  CHECK(snowy(5, 9, taiga, 0.8125) && !snowy(5, 9, taiga, 0.3125));
  Column desert = taiga;
  desert.biome = Biome::Desert;
  desert.temperature = 28;
  CHECK(snowChance(desert, 0.8125) == 0);
  Column sea = taiga;
  sea.height = 0;
  CHECK(snowChance(sea, 0.8125) == 0);
  // A thaw leaves patches: about as many snowy columns as the chance says.
  Column thaw = taiga;
  thaw.temperature = 15 + 0.5f;  // mean 15.5 - 16 - 1 = -1.5 in midwinter: chance 0.83
  const float p = snowChance(thaw, 0.8125);
  int n = 0;
  for (int x = 0; x < 400; x += 4)
    for (int z = 0; z < 400; z += 4) n += snowy(x, z, thaw, 0.8125);
  std::printf("  thaw: chance %.2f, %d of 10000 snowy\n", p, n);
  CHECK(p > 0.5f && p < 1 && n > 10000 * (p - 0.1f) && n < 10000 * (p + 0.1f));

  CHECK(leafStage(Foliage::Deciduous, Biome::TemperateForest, 10, 2) == LeafStage::Turning);
  CHECK(leafStage(Foliage::Deciduous, Biome::TemperateForest, 6, 2) == LeafStage::Autumn);
  CHECK(leafStage(Foliage::Deciduous, Biome::TemperateForest, 0, 3) == LeafStage::Bare);
  CHECK(leafStage(Foliage::Deciduous, Biome::TemperateForest, 6, 0) == LeafStage::Budding);
  CHECK(leafStage(Foliage::Deciduous, Biome::TemperateForest, 18, 1) == LeafStage::Green);
  CHECK(leafStage(Foliage::Deciduous, Biome::Jungle, 0, 3) == LeafStage::Green);
  CHECK(leafStage(Foliage::Evergreen, Biome::Taiga, -20, 3) == LeafStage::Green);
  CHECK(leafStage(Foliage::Withers, Biome::Grasslands, 1, 3) == LeafStage::Bare);
  CHECK(leafStage(Foliage::Withers, Biome::Grasslands, 15, 1) == LeafStage::Green);
  // The data: broadleaf trees drop their leaves; berries and nuts only come in their seasons.
  const FeatureDef& oak = g_features.def(std::uint16_t(g_features.find("tree_broadleaf")));
  CHECK(oak.foliage == Foliage::Deciduous && oak.models.size() == 2 && oak.models[1].leaves);
  for (const FeatureDrop& d : oak.drops)
    if (d.item == "pb:nuts") CHECK(d.seasons == kAutumnBit);
  const FeatureDef& bush = g_features.def(std::uint16_t(g_features.find("berry_bush")));
  CHECK(bush.foliage == Foliage::Withers && bush.models[1].seasons == (kSummerBit | kAutumnBit));
  CHECK(g_features.def(std::uint16_t(g_features.find("tree_conifer"))).foliage == Foliage::Evergreen);

  // Snow on the tops of a cold chunk in winter, and none in summer.
  WorldSettings s;
  s.seed = 4;
  s.generatorVersion = 4;
  WorldGen g(s, &g_features);
  Terrain t(g);
  std::int64_t cx = 0, cz = 0;
  bool found = false;
  for (std::int64_t z = -100000; z < 100000 && !found; z += 997)
    for (std::int64_t x = -100000; x < 100000 && !found; x += 1031) {
      const Column c = g.column(x, z);
      if (c.biome == Biome::Taiga && c.height > 4) {
        cx = floorDiv(x, kChunkCells);
        cz = floorDiv(z, kChunkCells);
        found = true;
      }
    }
  CHECK(found);
  const MatInfo& snow = matInfo(Mat::Snow);
  auto snowTops = [&](const ChunkMesh& m) {
    int n = 0;
    for (std::size_t v = 0; v * 3 < m.mesh.pos.size(); ++v)
      if (m.mesh.nrm[v * 3 + 1] > 0.9f && m.mesh.col[v * 4] == snow.r && m.mesh.col[v * 4 + 1] == snow.g &&
          m.mesh.col[v * 4 + 2] == snow.b)
        ++n;
    return n;
  };
  ChunkMesh none, summer, winter;
  meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), none);
  meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), summer, 0.3125);
  meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), winter, 0.8125);
  std::printf("  taiga chunk %lld,%lld: snowy top vertices %d none, %d summer, %d winter\n", (long long)cx, (long long)cz,
              snowTops(none), snowTops(summer), snowTops(winter));
  CHECK(snowTops(summer) == snowTops(none));
  CHECK(snowTops(winter) > snowTops(none) + 100);
  CHECK(winter.snowYear == 0.8125 && none.snowYear < 0);
  CHECK(winter.climate.swingMin >= seasonalSwing(Biome::Taiga) - 6 && winter.climate.tMax < 15);
  // The renderer re-meshes only when a new day's snow could differ.
  CHECK(winter.climate.sameSnow(0.3125, 0.30));
  CHECK(!winter.climate.sameSnow(0.3125, 0.8125));
  CHECK(winter.climate.sameSnow(-1, 0.3125));
}

static void testWaves() {
  const Waves a(7), b(7), c(8);
  CHECK(a.trains()[0].dirX == b.trains()[0].dirX && a.trains()[2].phase0 == b.trains()[2].phase0);
  CHECK(a.windX() != c.windX() || a.windZ() != c.windZ());
  // Deep-water waves (w^2 = g k), running downwind or near it.
  for (const WaveTrain& w : a.trains()) {
    CHECK(std::abs(double(w.omega) * w.omega - Waves::kGravity * w.k) < 1e-3 * Waves::kGravity * w.k);
    CHECK(w.dirX * a.windX() + w.dirZ * a.windZ() > 0.3);
  }
  // The sea swings between calm and rough, smoothly.
  double lo = 9, hi = 0, jump = 0, prev = a.seaState(0);
  for (double t = 0; t < 200000; t += 10) {
    const double st = a.seaState(t);
    lo = std::min(lo, st);
    hi = std::max(hi, st);
    jump = std::max(jump, std::abs(st - prev));
    prev = st;
  }
  CHECK(lo >= 0.45 - 1e-9 && hi <= 1.5 + 1e-9 && lo < 0.6 && hi > 1.2 && jump < 0.05);
  // Heights stay within the trains' reach; slopes match the heights; still water (scale 0) has none.
  double maxH = 0;
  for (int i = 0; i < 2000; ++i) {
    const double x = (noise::unit(noise::hash(1, 1, i, 0)) - 0.5) * 2e5, z = (noise::unit(noise::hash(1, 2, i, 0)) - 0.5) * 2e5;
    const double t = noise::unit(noise::hash(1, 3, i, 0)) * 1e5;
    const double h = a.height(x, z, t);
    CHECK(std::abs(h) <= a.maxAmplitude() * a.seaState(t) + 1e-9);
    maxH = std::max(maxH, std::abs(h));
    double dx = 0, dz = 0;
    a.slope(x, z, t, 0.7, dx, dz);
    const double e = 1e-3;
    CHECK(std::abs(dx - (a.height(x + e, z, t, 0.7) - a.height(x - e, z, t, 0.7)) / (2 * e)) < 1e-4);
    CHECK(std::abs(dz - (a.height(x, z + e, t, 0.7) - a.height(x, z - e, t, 0.7)) / (2 * e)) < 1e-4);
  }
  CHECK(maxH > 0.15 && a.height(1, 2, 3, 0) == 0);
  // The shader's sum (phases at the render origin, then floats relative to it) is the same surface, 5,000 km out.
  double worst = 0;
  for (int i = 0; i < 200; ++i) {
    const double ox = 4.9e6 + i * 977.0, oz = -3.3e6 - i * 431.0, t = 123456.7 + i * 3.1;
    const float px = float((noise::unit(noise::hash(2, 1, i, 0)) - 0.5) * 400), pz = float((noise::unit(noise::hash(2, 2, i, 0)) - 0.5) * 400);
    float h = 0;
    for (int k = 0; k < Waves::kTrains; ++k) {
      const WaveTrain& w = a.trains()[std::size_t(k)];
      h += float(double(w.amp) * a.seaState(t)) * std::sin(w.k * w.dirX * px + w.k * w.dirZ * pz + a.phaseAt(k, ox, oz, t));
    }
    worst = std::max(worst, std::abs(double(h) - a.height(ox + px, oz + pz, t)));
  }
  CHECK(worst < 2e-3);
  // Swell strength: none at the waterline, full from 2.5 m down, a fifth on rivers and lakes.
  CHECK(Waves::waveScale(0, false) == 0 && Waves::waveScale(3, false) == 1);
  CHECK(std::abs(Waves::waveScale(3, true) - 0.2f) < 1e-6 && Waves::waveScale(1, false) > 0.2f && Waves::waveScale(1, false) < 0.8f);
  // River currents: none outside the channel; faster mid-stream, on big rivers, slower across a delta.
  float vx = 9, vz = 9;
  riverCurrent(20, 5, 0, 1, 0, vx, vz);
  CHECK(vx == 0 && vz == 0);
  riverCurrent(20, -10, 0, 0, 1, vx, vz);
  const float mid = vz;
  CHECK(vx == 0 && mid > 0.4f && mid < 0.5f);
  riverCurrent(20, -1, 0, 0, 1, vx, vz);
  CHECK(vz > 0 && vz < mid * 0.6f);
  riverCurrent(140, -70, 0, 0, 1, vx, vz);
  const float big = vz;
  CHECK(big > 1.3f && big <= 1.5f);
  riverCurrent(140, -70, 1, 0, 1, vx, vz);
  CHECK(std::abs(vz - 0.4f * big) < 1e-4f);
}

static void testWater() {
  WorldSettings s;
  s.seed = 7;
  WorldGen g(s, &g_features);
  Terrain t(g);
  const double z = 131000;
  auto height = [&](double x) { return g.column(std::int64_t(std::floor(x / kCellM)), std::int64_t(std::floor(z / kCellM))).height; };
  // A coast west of the start in seed 7: land to the east, a shallow shelf to the west.
  double sea = 0, land = 0;
  for (double x = -356100; x > -362000 && !sea; x -= 20)
    if (height(x) < -45) sea = x;
  for (double x = -356500; x < -350000 && !land; x += 20)
    if (height(x) >= 3) land = x;
  CHECK(sea != 0 && land != 0);
  const WaterPoint ws = waterPoint(t, sea, z);
  CHECK(ws.water && !ws.frozen && !ws.inland && ws.scale == 1 && ws.depthM > 5.3 && ws.flowX == 0 && ws.flowZ == 0);
  CHECK(!waterPoint(t, land, z).water);
  // A jungle river: inland, and flowing the way the generator's river runs.
  const WorldGen::River r = g.river(136444, 131859);
  CHECK(r.bank < -5 && r.width > 12);
  const WaterPoint wr = waterPoint(t, 136444, 131859);
  const double speed = std::hypot(wr.flowX, wr.flowZ);
  CHECK(wr.water && wr.inland && wr.scale < 0.21f && speed > 0.25 && speed < 1.5);
  CHECK((wr.flowX * r.flowX + wr.flowZ * r.flowZ) / speed > 0.99);

  // The surface's grid round the coast.
  CHECK(WaterSurface::levelsFor(40) == 1 && WaterSurface::levelsFor(60) == 2 && WaterSurface::levelsFor(201.6 + 9.6) == 3);
  std::int64_t ai = 1, aj = 1;
  WaterSurface::anchorFor(0.1, -0.1, ai, aj);
  CHECK(ai == 0 && aj == 0);
  WaterSurface::anchorFor(19.2 * 1.6, -19.2 * 2.6, ai, aj);
  CHECK(ai == 32 && aj == -48);
  const double cx = land - 12;  // on the shore: dry to the east, water to the west
  for (std::int64_t ccx = -6; ccx <= 6; ++ccx)  // make the ground (the game streams it in)
    for (std::int64_t ccz = -6; ccz <= 6; ++ccz)
      t.chunk(floorDiv(std::int64_t(cx / kCellM), kChunkCells) + ccx, floorDiv(std::int64_t(z / kCellM), kChunkCells) + ccz);
  WaterSurface surf(t);
  CHECK(surf.update(cx, z, 40, 100000) > 50 && surf.tiles() > 50);
  CHECK(surf.update(cx, z, 40, 100000) == 0);  // nothing new
  for (int l = 0; l < WaterSurface::kLevels; ++l) surf.takeChanged(l);
  // Samples agree with the water at each spot: depth on wet ground, none on dry.
  int wet = 0, dry = 0, wrong = 0;
  std::int64_t wi = 0, wj = 0;
  for (std::int64_t j = -20; j <= 20; ++j)
    for (std::int64_t i = -20; i <= 20; ++i) {
      const std::int64_t si = std::int64_t(std::floor(cx / WaterSurface::kStepM)) + i, sj = std::int64_t(std::floor(z / WaterSurface::kStepM)) + j;
      const WaterPoint p = waterPoint(t, (double(si) * WaterSurface::kStepCells + 0.5) * kCellM, (double(sj) * WaterSurface::kStepCells + 0.5) * kCellM, false);
      const WaterSurface::Sample smp = surf.sample(si, sj);
      if (p.water != (smp[1] > 0)) ++wrong;
      if (p.water) {
        ++wet;
        wi = si;
        wj = sj;
        if (std::abs(smp[1] / 255.0f * WaterSurface::kDepthFull - std::max(p.depthM, 0.12f)) > 0.05f) ++wrong;
      } else {
        ++dry;
      }
    }
  std::printf("  water samples by the shore: %d wet, %d dry, %d wrong\n", wet, dry, wrong);
  CHECK(wrong == 0 && wet > 100 && dry > 100);
  // The middle square: whole triangles, within its reach, foam marked along the shore only.
  std::vector<float> pos, shore;
  std::vector<std::uint8_t> rgba;
  WaterSurface::anchorFor(cx, z, ai, aj);
  surf.build(0, ai, aj, pos, rgba, shore);
  const std::size_t verts = pos.size() / 3;
  CHECK(verts > 0 && verts % 3 == 0 && rgba.size() == verts * 4 && shore.size() == verts * 2);
  const float reach = float(WaterSurface::kHalfSteps * WaterSurface::kStepM) + 1e-3f;
  bool inside = true;
  int shoreVerts = 0;
  for (std::size_t v = 0; v < verts; ++v) {
    inside = inside && std::abs(pos[v * 3]) <= reach && std::abs(pos[v * 3 + 2]) <= reach && pos[v * 3 + 1] == 0;
    if (shore[v * 2] > 0) ++shoreVerts;
  }
  CHECK(inside && shoreVerts > 0 && shoreVerts < int(verts) / 2);
  CHECK(verts < std::size_t(96 * 96 * 6));  // dry squares left out
  std::vector<float> ring, ringShore;
  surf.build(1, ai, aj, ring, rgba, ringShore);
  for (std::size_t v = 0; v < ring.size() / 3; ++v)  // nothing inside the middle square
    CHECK(std::max(std::abs(ring[v * 3]), std::abs(ring[v * 3 + 2])) >= reach - 2e-3f);
  // Filling in the water redoes that chunk: the sample goes dry and the middle square is due for a rebuild.
  t.setCell(wi * WaterSurface::kStepCells, -1, wj * WaterSurface::kStepCells, Mat::Sand);
  const int redone = surf.update(cx, z, 40, 100000);  // its chunk, and a neighbour when it's on the edge
  CHECK(redone >= 1 && redone <= 4);
  CHECK(surf.sample(wi, wj)[1] == 0 && surf.takeChanged(0) && !surf.takeChanged(0));
}

int main() {
  std::string errors;
  if (!g_lib.loadPack("data", errors) || !g_features.load("data/world/features.json", errors)) {
    std::printf("can't load data: %s\n", errors.c_str());
    return 1;
  }
  testFeatureData();
  testDeterminism();
  testBiomesAndShape();
  testInfinite();
  testContinents();
  testSeaways();
  testWaves();
  testWater();
  testFeatures();
  testLoading();
  testTerrainCells();
  testTerrainAsGround();
  testBuildingOnTerrain();
  testMesher();
  testRealHills();
  testClimate();
  return testResult();
}
