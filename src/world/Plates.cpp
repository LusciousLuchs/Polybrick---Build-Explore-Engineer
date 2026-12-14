// Generator version 5: continents with open sea between them, and rivers with deltas. See docs/ARCHITECTURE.md
// ("Rivers and seaways").
//
// Continents: sites on a jittered grid 450 km apart each hold a continent, a scatter of islands or open ocean. A
// continent is one to four lobes (stretched ovals turned any way: a body, an arm, a subcontinent) sized to the room
// between it and its neighbours and blended into one; its field rises towards its middle, and noise at several scales
// gives it the rest of its shape: broad swellings, peninsulas and gulfs, bays and headlands, islets. Where two
// continents would meet, a strait parts them (wherever the two highest continents' fields are nearly level, it is
// sea), so every landmass has open water all round and every sea joins every other: a boat can reach any continent.
//
// Rivers drain a coarser network: sites 4 km apart, each flowing to its steepest neighbour down the land's broad shape
// (out of a hollow, to the lowest site a few beyond its rim) until it reaches the sea. Each site counts the sites that
// drain through it; with enough, a river runs from it to the next site down, along a smooth curve with a meander, seen
// through a warp that bends it over hundreds of metres. Rivers are cut to sea level (the world's water is the sea),
// so a boat can sail up any of them; they widen and deepen downstream and lie in a floodplain inside a valley, steeper
// through mountains. A rare hollow with no way out holds a lake. Where a big river reaches the sea it builds a delta:
// a lobe of low, marshy land out into the sea, split by distributaries that run on out to open water.
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <utility>
#include <vector>

#include "world/Noise.hpp"
#include "world/WorldGen.hpp"

namespace pb::world {

namespace {

// Salts: distinct from WorldGen.cpp's (which stop at 3437).
enum Salt5 : std::uint64_t {
  kPlateSite = 3535, kPlateWarp = 3636 /* to 3639 */, kPlateKind = 3737, kShape = 3838, kShape2 = 3939,
  kCoast5 = 4040, kIslands5 = 4141, kDrain = 4242, kRiverSite = 4343, kMeander = 4444, kDelta = 4545 /* to 4547 */,
  kRiverWarp = 4646 /* and 4647 */, kDistrib = 4747, kOceanFloor = 4848,
};

constexpr double kPlateSpacing = 450000;  // metres between continent sites
constexpr double kSeaway = 24000;         // the field difference that makes a strait between two continents (metres:
                                          // the strait is about this wide where they would otherwise meet)
constexpr double kFieldScale = 40000;     // the continent value is the field over this (v4's scale)
constexpr int kMaxLobes = 6;

constexpr double kRiverSpacing = 4000;    // metres between river sites
constexpr int kRiverAcc = 4;              // sites draining through a site before a river runs from it
constexpr int kJump = 3;                  // how far (in sites) a river looks for a way out of a hollow
constexpr int kDeltaAcc = 30;             // ...and before it builds a delta at the sea
constexpr double kRiverReach = 2500;      // how far beyond its bank a river's valley can reach (metres)
constexpr int kRiverPts = 13;             // points along a river from one site to the next
constexpr int kMouthPts = 4;              // and on out to sea from its mouth
constexpr double kMouthStep = 1500;       // (metres apart)
constexpr int kDeltaPts = 9;
constexpr int kMaxDistrib = 4;

constexpr double kPi = 3.141592653589793;

double riverWidth(int acc) { return std::min(140.0, 7.0 * std::sqrt(double(acc) / kRiverAcc)); }
double riverDepth(double width) { return 1.5 + width / 25.0; }

// The height a river cuts to, by distance d from its middle: a rounded channel below sea level, a gently rising
// floodplain beside it, then the valley's walls.
double channelProfile(double d, double hw, double depth, double wall) {
  const double bank = d - hw;
  if (bank < 0) {
    const double k = d / hw;
    return 0.3 - (depth + 0.3) * (1 - k * k);
  }
  const double flood = 8 * hw + 60;
  if (bank < flood) return 0.3 + 0.004 * bank;
  return 0.3 + 0.004 * flood + wall * (bank - flood);
}

// The squared distance from (x, z) to a polyline, and the direction of its nearest piece.
void polylineDistance(const double* px, const double* pz, int n, double x, double z, double& best, double& tx,
                      double& tz) {
  if (n == 1) {
    const double d2 = (x - px[0]) * (x - px[0]) + (z - pz[0]) * (z - pz[0]);
    if (d2 < best) best = d2;
    return;
  }
  for (int k = 0; k + 1 < n; ++k) {
    const double ax = px[k], az = pz[k], bx = px[k + 1] - ax, bz = pz[k + 1] - az;
    const double len2 = bx * bx + bz * bz;
    double t = len2 > 0 ? ((x - ax) * bx + (z - az) * bz) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const double dx = x - (ax + bx * t), dz = z - (az + bz * t);
    const double d2 = dx * dx + dz * dz;
    if (d2 < best) {
      best = d2;
      const double len = std::sqrt(len2);
      if (len > 0) {
        tx = bx / len;
        tz = bz / len;
      }
    }
  }
}

}  // namespace

// ---- Continents ------------------------------------------------------------------------------------------------------

namespace {
// A continent's site and its lobes, worked out once per thread and kept: a column looks at the 25 sites around it, its
// neighbours at the same ones. A site's slot comes from where it is on the grid (8 x 8), so those 25 never collide.
struct Lobe {
  double x, z, ct, st, stretch, rad;
};
struct ContinentSite {
  std::uint64_t gen = ~0ull;
  std::int64_t i = 0, j = 0;
  double x = 0, z = 0, reach = 0;
  int lobes = 0;
  Lobe lobe[kMaxLobes];
};
thread_local std::array<ContinentSite, 64> t_continents;

// The continent's own height field at (x, z) (metres: how far in from its rim, roughly): its lobes blended by a smooth
// maximum, so they merge without a crease.
double continentCore(const ContinentSite& c, double x, double z) {
  double core = -1e9;
  for (int l = 0; l < c.lobes; ++l) {
    const Lobe& L = c.lobe[l];
    const double dx = x - L.x, dz = z - L.z;
    const double pu = (dx * L.ct + dz * L.st) / L.stretch, pv = (dz * L.ct - dx * L.st) * L.stretch;
    const double g = L.rad - std::sqrt(pu * pu + pv * pv);
    const double k = 25000.0, hk = std::max(k - std::fabs(core - g), 0.0) / k;
    core = std::max(core, g) + hk * hk * k * 0.25;
  }
  return core;
}
}  // namespace

namespace {
// The broad part of the continent field at (mx, mz): it changes only over kilometres, so it is worked out on a grid
// (kNode apart) and blended between, leaving only the fine detail of the coasts to work out column by column.
struct Coarse {
  double land = 0;       // the highest continent, roughened broadly (metres)
  double apart = 0;      // how far apart the two highest continents are, less a strait's worth (below 0: the strait)
  double potential = 0;  // what water runs down
};
constexpr double kNode = 64;

Coarse plateCoarse(std::uint64_t seed, float landAmount, std::uint64_t gen, double mx, double mz) {
  // Continents are seen through a broad warp (gentle enough never to fold), so even their lobes aren't true ovals.
  const double wx = mx + noise::fbm(seed, kPlateWarp, mx / 200000.0, mz / 200000.0, 3) * 40000.0 +
                    noise::fbm(seed, kPlateWarp + 2, mx / 60000.0, mz / 60000.0, 2) * 7000.0;
  const double wz = mz + noise::fbm(seed, kPlateWarp + 1, mx / 200000.0, mz / 200000.0, 3) * 40000.0 +
                    noise::fbm(seed, kPlateWarp + 3, mx / 60000.0, mz / 60000.0, 2) * 7000.0;
  const std::int64_t ci = std::int64_t(std::floor(wx / kPlateSpacing));
  const std::int64_t cj = std::int64_t(std::floor(wz / kPlateSpacing));
  // Each site on a jittered grid holds a continent, a scatter of islands or open ocean. A continent is one to four
  // lobes, each a stretched oval turned any way (a body, an arm, a subcontinent); islands are a handful of small ones.
  // The world's land setting makes open ocean rarer or commoner and every landmass bigger or smaller.
  const double land = double(landAmount) - 0.5;
  const double oceanShare = std::clamp(0.2 - land * 0.3, 0.03, 0.6), islandShare = 0.15;
  const double grow = 1.0 + land * 0.8;
  double f1 = -1e9, f2 = -1e9;  // the two highest continents here
  for (std::int64_t j = cj - 2; j <= cj + 2; ++j)
    for (std::int64_t i = ci - 2; i <= ci + 2; ++i) {
      ContinentSite& c = t_continents[std::size_t((std::uint64_t(i) & 7) << 3 | (std::uint64_t(j) & 7))];
      if (c.gen != gen || c.i != i || c.j != j) {
        c = ContinentSite{};
        c.gen = gen;
        c.i = i;
        c.j = j;
        const std::uint64_t h = noise::hash(seed, kPlateSite, i, j);
        c.x = (double(i) + 0.15 + 0.7 * noise::unit(h)) * kPlateSpacing;
        c.z = (double(j) + 0.15 + 0.7 * noise::unit(noise::mix64(h))) * kPlateSpacing;
        const double kind = noise::unit(noise::hash(seed, kPlateKind, i, j));
        if (kind >= oceanShare) {
          // The room it has: all the way to an ocean site, most of the way to another landmass's.
          double room = 1e9;
          for (int b = -1; b <= 1; ++b)
            for (int a = -1; a <= 1; ++a) {
              if (!a && !b) continue;
              const std::uint64_t hn = noise::hash(seed, kPlateSite, i + a, j + b);
              const double nx = (double(i + a) + 0.15 + 0.7 * noise::unit(hn)) * kPlateSpacing;
              const double nz = (double(j + b) + 0.15 + 0.7 * noise::unit(noise::mix64(hn))) * kPlateSpacing;
              const bool sea = noise::unit(noise::hash(seed, kPlateKind, i + a, j + b)) < oceanShare;
              room = std::min(room, std::sqrt((nx - c.x) * (nx - c.x) + (nz - c.z) * (nz - c.z)) * (sea ? 1.0 : 0.72));
            }
          const bool islands = kind < oceanShare + islandShare;
          c.lobes = islands ? 3 + int(h >> 40 & 3) : 1 + int(h >> 40 & 1) + int(h >> 44 & 1) + int(h >> 48 & 1);
          for (int l = 0; l < c.lobes; ++l) {
            const std::uint64_t hl = noise::mix64(h + 101 + std::uint64_t(l) * 17);
            auto r = [&](std::uint64_t k) { return noise::unit(noise::mix64(hl + k)); };
            Lobe& L = c.lobe[l];
            const double ang = r(0) * 2 * kPi;
            const double dist = r(1) * (islands ? 0.6 : l == 0 ? 0.15 : 0.6) * room;
            L.x = c.x + std::cos(ang) * dist;
            L.z = c.z + std::sin(ang) * dist;
            L.stretch = 1.0 + 0.8 * r(3);
            const double th = r(4) * kPi;
            L.ct = std::cos(th);
            L.st = std::sin(th);
            L.rad = (islands ? 0.06 + 0.12 * r(2) : l == 0 ? 0.6 + 0.3 * r(2) : 0.35 + 0.3 * r(2)) * room * grow;
            L.rad = std::min(L.rad, std::max(0.9 * room * grow - dist, 0.0) / L.stretch);
            c.reach = std::max(c.reach, dist + L.rad * L.stretch);
          }
        }
      }
      if (!c.lobes) continue;
      const double core = continentCore(c, wx, wz);
      if (core > f1) {
        f2 = f1;
        f1 = core;
      } else if (core > f2) {
        f2 = core;
      }
    }
  Coarse out;
  // The land: the highest continent, its shape roughened by noise: broad swellings, peninsulas and gulfs.
  const double broad = noise::fbm(seed, kShape, mx / 180000.0, mz / 180000.0, 4) * 130000.0;
  const double lobes = noise::fbm(seed, kShape2, mx / 35000.0, mz / 35000.0, 3) * 32000.0;
  out.land = std::max(f1, -200000.0) + broad + lobes;
  // Where two continents would meet, a strait parts them, wandering a little: so every continent has open sea all
  // round, and every sea joins every other. (Its middle, where the two are level, is always sea.)
  out.apart = std::min(f1 - f2, 1e7) - kSeaway +
              noise::fbm(seed, kShape2 + 1, mx / 40000.0, mz / 40000.0, 3) * 14000.0 +
              noise::fbm(seed, kShape2 + 2, mx / 9000.0, mz / 9000.0, 2) * 4000.0;
  // Water runs down the land's broad shape, from the high middles to the coasts (and wobbles).
  out.potential = std::max(f1, -200000.0) + broad + 0.5 * lobes +
                  noise::fbm(seed, kDrain, mx / 30000.0, mz / 30000.0, 3) * 6000.0;
  return out;
}

struct CoarseNode {
  std::uint64_t gen = ~0ull;
  std::int64_t i = 0, j = 0;
  Coarse c;
};
thread_local std::vector<CoarseNode> t_nodes;
}  // namespace

double WorldGen::plateField(double mx, double mz, double* edgeOut, double* potential, bool exact) const {
  if (t_nodes.empty()) t_nodes.resize(4096);
  const double gx = mx / kNode, gz = mz / kNode;
  const std::int64_t i0 = std::int64_t(std::floor(gx)), j0 = std::int64_t(std::floor(gz));
  const double tx = gx - double(i0), tz = gz - double(j0);
  Coarse k;
  // A lone point (a river's site, say) is worked out exactly rather than from four grid points no one else will use.
  if (exact) k = plateCoarse(s_.seed, s_.landAmount, dropKey_, mx, mz);
  for (int b = 0; b < 2 && !exact; ++b)
    for (int a = 0; a < 2; ++a) {
      const std::int64_t i = i0 + a, j = j0 + b;
      CoarseNode& n = t_nodes[std::size_t((std::uint64_t(i) & 63) << 6 | (std::uint64_t(j) & 63))];
      if (n.gen != dropKey_ || n.i != i || n.j != j) {
        n.gen = dropKey_;
        n.i = i;
        n.j = j;
        n.c = plateCoarse(s_.seed, s_.landAmount, dropKey_, double(i) * kNode, double(j) * kNode);
      }
      const double w = (a ? tx : 1 - tx) * (b ? tz : 1 - tz);
      k.land += n.c.land * w;
      k.apart += n.c.apart * w;
      k.potential += n.c.potential * w;
    }
  const std::uint64_t seed = s_.seed;
  double fp = k.land;
  fp += noise::fbm(seed, kCoast5, mx / 5000.0, mz / 5000.0, 3) * 2500.0;   // bays and headlands
  fp += noise::fbm(seed, kIslands5, mx / 500.0, mz / 500.0, 3) * 500.0;    // ragged coasts, islets
  const double f = std::max(std::min(fp, k.apart), -40000.0);
  if (edgeOut) *edgeOut = std::min(0.5 * k.apart, 1e6);
  if (potential) *potential = k.potential;
  return f;
}

double WorldGen::continentV5(double mx, double mz, double* edge) const {
  return plateField(mx, mz, edge, nullptr) / kFieldScale;
}

double WorldGen::continentAt(double mx, double mz) const {
  // (A region's site: a lone point, so worked out exactly.)
  return s_.generatorVersion >= 5 ? plateField(mx, mz, nullptr, nullptr, true) / kFieldScale : continentV4(mx, mz);
}

double WorldGen::plateEdge(double mx, double mz) const {
  if (s_.generatorVersion < 5) return 1e9;
  double edge = 1e9;
  plateField(mx, mz, &edge, nullptr);
  return edge;
}

// ---- The drainage network ---------------------------------------------------------------------------------------------

struct WorldGen::RiverSite {
  std::uint64_t gen = 0;
  std::int64_t i = 0, j = 0;
  double x = 0, z = 0;              // where it is (metres)
  double p = 0;                     // the potential water runs down
  double f = 0;                     // the continent field there (above 0: land)
  double edge = 0;
  std::int8_t rawDi = 0, rawDj = 0; // its steepest neighbour (0, 0: none)
  std::int8_t di = 0, dj = 0;       // downstream, once crossings are settled (0, 0: none: the sea, or a hollow)
  std::int8_t ui = 0, uj = 0;       // the biggest stream flowing in (0, 0: none)
  std::uint8_t known = 0;           // 1: rawDi/rawDj worked out; 2: di/dj too
  int acc = 0;                      // sites draining through here, itself included (0: not counted yet)
};

namespace {
// Sites already worked out, per thread (terrain is generated on worker threads). Cleared now and then, never in the
// middle of a count, so references into it stay good while one is used.
thread_local std::unordered_map<std::uint64_t, WorldGen::RiverSite> t_sites;
constexpr std::size_t kSiteMemo = 40000;
}  // namespace

WorldGen::RiverSite& WorldGen::riverSite(std::int64_t i, std::int64_t j) const {
  const std::uint64_t key = noise::mix64(dropKey_ ^ noise::mix64(std::uint64_t(i) ^ noise::mix64(std::uint64_t(j) + 77)));
  auto [it, fresh] = t_sites.try_emplace(key);
  RiverSite& s = it->second;
  if (!fresh && s.gen == dropKey_ && s.i == i && s.j == j) return s;
  s = RiverSite{};
  s.gen = dropKey_;
  s.i = i;
  s.j = j;
  const std::uint64_t h = noise::hash(s_.seed, kRiverSite, i, j);
  s.x = (double(i) + 0.2 + 0.6 * noise::unit(h)) * kRiverSpacing;
  s.z = (double(j) + 0.2 + 0.6 * noise::unit(noise::mix64(h))) * kRiverSpacing;
  s.f = plateField(s.x, s.z, &s.edge, &s.p, true);
  return s;
}

void WorldGen::riverDown(RiverSite& s, bool resolved) const {
  if (!(s.known & 1)) {
    s.known |= 1;
    if (s.f > 0) {
      // The steepest way down among the eight around; failing that (a hollow), the steepest among the rings beyond:
      // the river cuts through the rim (rivers are cut to sea level anyway), so it always reaches the sea.
      double best = 0;
      for (int ring = 1; ring <= kJump && best == 0; ++ring)
        for (int b = -ring; b <= ring; ++b)
          for (int a = -ring; a <= ring; ++a) {
            if (std::max(std::abs(a), std::abs(b)) != ring) continue;
            const RiverSite& n = riverSite(s.i + a, s.j + b);
            const double d = std::sqrt((n.x - s.x) * (n.x - s.x) + (n.z - s.z) * (n.z - s.z));
            const double slope = (s.p - n.p) / d;
            if (slope > best) {
              best = slope;
              s.rawDi = std::int8_t(a);
              s.rawDj = std::int8_t(b);
            }
          }
    }
  }
  if (!resolved || (s.known & 2)) return;
  s.known |= 2;
  s.di = s.rawDi;
  s.dj = s.rawDj;
  // Two rivers mustn't cross corner to corner: where this one would cross another, the higher of the two keeps its way
  // and this one goes straight down instead (to the lower of the two sites beside it, if either is lower).
  if (std::abs(s.di) == 1 && std::abs(s.dj) == 1) {
    RiverSite& a = riverSite(s.i + s.di, s.j);
    RiverSite& b = riverSite(s.i, s.j + s.dj);
    riverDown(a, false);
    riverDown(b, false);
    const bool aToB = a.rawDi == -s.di && a.rawDj == s.dj, bToA = b.rawDi == s.di && b.rawDj == -s.dj;
    const RiverSite* other = aToB ? &a : bToA ? &b : nullptr;
    if (other && other->p > s.p) {
      const RiverSite* lower = a.p < b.p ? &a : &b;
      if (lower->p < s.p) {
        s.di = std::int8_t(lower->i - s.i);
        s.dj = std::int8_t(lower->j - s.j);
      }
    }
  }
}

int WorldGen::riverAcc(std::int64_t i, std::int64_t j) const {
  {
    RiverSite& s = riverSite(i, j);
    if (s.f <= 0) return 0;
    if (s.acc) return s.acc;
  }
  // Every site upstream, found from this one out (each before those that flow into it)...
  std::vector<std::pair<std::int64_t, std::int64_t>> stack{{i, j}}, order;
  auto flowsInto = [&](RiverSite& n, std::int64_t a, std::int64_t b) {
    if (n.f <= 0) return false;
    riverDown(n, true);
    return n.i + n.di == a && n.j + n.dj == b && (n.di || n.dj);
  };
  while (!stack.empty() && order.size() < 20000) {
    const auto [a, b] = stack.back();
    stack.pop_back();
    order.push_back({a, b});
    for (int db = -kJump; db <= kJump; ++db)
      for (int da = -kJump; da <= kJump; ++da) {
        if (!da && !db) continue;
        RiverSite& n = riverSite(a + da, b + db);
        if (n.acc == 0 && flowsInto(n, a, b)) stack.push_back({n.i, n.j});
      }
  }
  // ...then counted from the top down.
  for (std::size_t k = order.size(); k-- > 0;) {
    RiverSite& s = riverSite(order[k].first, order[k].second);
    int acc = 1, biggest = 0;
    for (int db = -kJump; db <= kJump; ++db)
      for (int da = -kJump; da <= kJump; ++da) {
        if (!da && !db) continue;
        RiverSite& n = riverSite(s.i + da, s.j + db);
        if (!flowsInto(n, s.i, s.j)) continue;
        const int up = std::max(n.acc, 1);
        acc += up;
        if (up > biggest) {
          biggest = up;
          s.ui = std::int8_t(da);
          s.uj = std::int8_t(db);
        }
      }
    s.acc = acc;
  }
  return riverSite(i, j).acc;
}

// ---- River courses ------------------------------------------------------------------------------------------------

struct WorldGen::RiverShape {
  std::uint64_t gen = ~0ull;
  std::int64_t i = 0, j = 0;
  bool river = false;
  double width = 0, depth = 0;
  double x0 = 0, z0 = 0, x1 = 0, z1 = 0;   // bounds, valley and delta included
  int n = 0;                               // points along it (1: a lake in a hollow)
  double px[kRiverPts + kMouthPts] = {}, pz[kRiverPts + kMouthPts] = {};
  // The delta: a lobe around (cx, cz), facing (dx, dz) out to sea, about rd across; distributaries through it.
  bool delta = false;
  double cx = 0, cz = 0, dx = 0, dz = 0, rd = 0;
  int nd = 0;
  double qx[kMaxDistrib][kDeltaPts] = {}, qz[kMaxDistrib][kDeltaPts] = {};
  double dwidth = 0, ddepth = 0;
};

namespace {
// Courses already worked out, per thread: a column looks at the 49 sites around it, its neighbours at the same ones.
// A course's slot comes from where its site is on the grid (32 x 32), so those 49 never push each other out.
thread_local std::vector<WorldGen::RiverShape> t_shapes;
}  // namespace

const WorldGen::RiverShape& WorldGen::riverShape(std::int64_t i, std::int64_t j) const {
  if (t_shapes.empty()) t_shapes.resize(1024);
  RiverShape& sh = t_shapes[std::size_t((std::uint64_t(i) & 31) << 5 | (std::uint64_t(j) & 31))];
  if (sh.gen == dropKey_ && sh.i == i && sh.j == j) return sh;
  if (t_sites.size() > kSiteMemo) t_sites.clear();
  sh = RiverShape{};
  sh.gen = dropKey_;
  sh.i = i;
  sh.j = j;
  const int acc = riverAcc(i, j);
  if (acc < kRiverAcc) return sh;
  const RiverSite& s = riverSite(i, j);
  sh.river = true;
  sh.width = riverWidth(acc);
  sh.depth = riverDepth(sh.width);
  const std::uint64_t h = noise::hash(s_.seed, kMeander, i, j);
  if (!s.di && !s.dj) {
    // A hollow with no way down: the river ends in a lake.
    sh.n = 1;
    sh.px[0] = s.x;
    sh.pz[0] = s.z;
    sh.width = 2 * (120 + 10 * std::sqrt(double(acc)));
    sh.depth = 2.5;
  } else {
    // A smooth curve through the sites (Catmull-Rom: it leaves this site along the line from the biggest stream
    // flowing in, and reaches the next along the line on from here), swung to one side and back for a meander.
    const RiverSite& d = riverSite(i + s.di, j + s.dj);
    double ux = 2 * s.x - d.x, uz = 2 * s.z - d.z;
    if (s.ui || s.uj) {
      const RiverSite& u = riverSite(i + s.ui, j + s.uj);
      ux = u.x;
      uz = u.z;
    }
    double ex = 2 * d.x - s.x, ez = 2 * d.z - s.z;
    if (d.f > 0) {
      RiverSite& dm = riverSite(d.i, d.j);
      riverDown(dm, true);
      if (dm.di || dm.dj) {
        const RiverSite& e = riverSite(d.i + dm.di, d.j + dm.dj);
        ex = e.x;
        ez = e.z;
      }
    }
    const double m0x = 0.5 * (d.x - ux), m0z = 0.5 * (d.z - uz), m1x = 0.5 * (ex - s.x), m1z = 0.5 * (ez - s.z);
    const double lx = d.x - s.x, lz = d.z - s.z, len = std::sqrt(lx * lx + lz * lz);
    const double nx = -lz / len, nz = lx / len;
    const double amp = std::min(0.1 * len, 400.0);
    const double a1 = noise::unit(h) * 2 - 1, a2 = noise::unit(noise::mix64(h)) * 2 - 1;
    sh.n = kRiverPts;
    for (int k = 0; k < kRiverPts; ++k) {
      const double t = double(k) / (kRiverPts - 1), t2 = t * t, t3 = t2 * t;
      const double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
      const double off = amp * (a1 * std::sin(kPi * t) + 0.45 * a2 * std::sin(2 * kPi * t));
      sh.px[k] = h00 * s.x + h10 * m0x + h01 * d.x + h11 * m1x + nx * off;
      sh.pz[k] = h00 * s.z + h10 * m0z + h01 * d.z + h11 * m1z + nz * off;
    }
    // A big river reaching the sea builds a delta where it crosses the coast.
    if (d.f <= 0 && acc >= kDeltaAcc) {
      double fPrev = s.f, ePrev = s.edge;
      for (int k = 1; k < kRiverPts; ++k) {
        double ek = 0;
        const double fk = k == kRiverPts - 1 ? d.f : plateField(sh.px[k], sh.pz[k], &ek, nullptr, true);
        if (k == kRiverPts - 1) ek = d.edge;
        if (fk < 0) {
          const double t = fPrev / (fPrev - fk);
          const double mx = sh.px[k - 1] + (sh.px[k] - sh.px[k - 1]) * t;
          const double mz = sh.pz[k - 1] + (sh.pz[k] - sh.pz[k - 1]) * t;
          const double edgeM = ePrev + (ek - ePrev) * t;
          double dx = sh.px[k] - sh.px[k - 1], dz = sh.pz[k] - sh.pz[k - 1];
          const double dl = std::sqrt(dx * dx + dz * dz);
          dx /= dl;
          dz /= dl;
          // Bigger rivers, bigger deltas; never reaching into the seaways.
          const double rd = std::min({1500.0 + 120.0 * std::sqrt(double(acc)), 6000.0, (edgeM - 4000.0) / 1.2});
          if (rd < 900) break;
          sh.delta = true;
          sh.rd = rd;
          sh.dx = dx;
          sh.dz = dz;
          sh.cx = mx + 0.2 * rd * dx;
          sh.cz = mz + 0.2 * rd * dz;
          sh.nd = rd > 3000 ? 4 : 3;
          sh.dwidth = std::max(6.0, 0.45 * sh.width);
          sh.ddepth = riverDepth(sh.dwidth);
          // Distributaries: from where the river splits, a little inland, fanning out to the lobe's front.
          const double spx = mx - 0.5 * rd * dx, spz = mz - 0.5 * rd * dz;
          for (int q = 0; q < sh.nd; ++q) {
            const std::uint64_t hq = noise::hash(s_.seed, kDistrib, i * 8 + q, j);
            const double ang = -0.8 + 1.6 * (q + 0.5) / sh.nd + (noise::unit(hq) - 0.5) * 0.25;
            const double ca = std::cos(ang), sa = std::sin(ang);
            const double r = rd / std::sqrt((ca / 0.9) * (ca / 0.9) + (sa / 1.1) * (sa / 1.1));
            const double fx = dx * ca - dz * sa, fz = dx * sa + dz * ca;
            const double ex2 = sh.cx + fx * (1.35 * r + 3000), ez2 = sh.cz + fz * (1.35 * r + 3000);
            const double vx = ex2 - spx, vz = ez2 - spz, vl = std::sqrt(vx * vx + vz * vz);
            const double sway = (noise::unit(noise::mix64(hq)) - 0.5) * 0.5 * rd;
            const double bx = spx + 0.5 * vx - vz / vl * sway, bz = spz + 0.5 * vz + vx / vl * sway;
            for (int k2 = 0; k2 < kDeltaPts; ++k2) {
              const double t = double(k2) / (kDeltaPts - 1), u = 1 - t;
              sh.qx[q][k2] = u * u * spx + 2 * u * t * bx + t * t * ex2;
              sh.qz[q][k2] = u * u * spz + 2 * u * t * bz + t * t * ez2;
            }
          }
          break;
        }
        fPrev = fk;
        ePrev = ek;
      }
    }
    // A river reaching the sea runs on out across the sea floor a little way, so it opens into water a boat can sail
    // even where its own delta, or a neighbour's, has built land out past where it meets the sea.
    if (d.f <= 0) {
      double tx = sh.px[kRiverPts - 1] - sh.px[kRiverPts - 2], tz = sh.pz[kRiverPts - 1] - sh.pz[kRiverPts - 2];
      const double tl = std::sqrt(tx * tx + tz * tz);
      if (tl > 0) {
        tx /= tl;
        tz /= tl;
        for (int k = 0; k < kMouthPts; ++k) {
          sh.px[kRiverPts + k] = d.x + tx * kMouthStep * (k + 1);
          sh.pz[kRiverPts + k] = d.z + tz * kMouthStep * (k + 1);
        }
        sh.n = kRiverPts + kMouthPts;
      }
    }
  }
  // Bounds: the course, its valley, and the delta.
  const double reach = 0.5 * sh.width + kRiverReach;
  sh.x0 = sh.x1 = sh.px[0];
  sh.z0 = sh.z1 = sh.pz[0];
  for (int k = 1; k < sh.n; ++k) {
    sh.x0 = std::min(sh.x0, sh.px[k]);
    sh.x1 = std::max(sh.x1, sh.px[k]);
    sh.z0 = std::min(sh.z0, sh.pz[k]);
    sh.z1 = std::max(sh.z1, sh.pz[k]);
  }
  sh.x0 -= reach;
  sh.z0 -= reach;
  sh.x1 += reach;
  sh.z1 += reach;
  if (sh.delta) {
    const double r = 1.7 * sh.rd + 3000 + sh.dwidth;
    sh.x0 = std::min(sh.x0, sh.cx - r);
    sh.z0 = std::min(sh.z0, sh.cz - r);
    sh.x1 = std::max(sh.x1, sh.cx + r);
    sh.z1 = std::max(sh.z1, sh.cz + r);
  }
  return sh;
}

double WorldGen::carveRivers(double mx, double mz, double edge, double mask, River* out) const {
  const std::uint64_t seed = s_.seed;
  // Bends: the course is seen through a warp (gentle enough never to fold, which would pinch the river shut), so it
  // swings to and fro over hundreds of metres, and its banks wander a little.
  const double wx = mx + noise::fbm(seed, kRiverWarp, mx / 900.0, mz / 900.0, 2) * 150.0 +
                    noise::fbm(seed, kRiverWarp + 2, mx / 200.0, mz / 200.0, 2) * 18.0;
  const double wz = mz + noise::fbm(seed, kRiverWarp + 1, mx / 900.0, mz / 900.0, 2) * 150.0 +
                    noise::fbm(seed, kRiverWarp + 3, mx / 200.0, mz / 200.0, 2) * 18.0;
  const std::int64_t ci = std::int64_t(std::floor(wx / kRiverSpacing));
  const std::int64_t cj = std::int64_t(std::floor(wz / kRiverSpacing));
  const double wall = 0.10 + 0.6 * mask;  // valleys are steeper through mountains: gorges
  double cut = 1e9, bestBank = 1e9, deltaS = 0;
  River r;
  for (std::int64_t j = cj - kJump - 1; j <= cj + kJump + 1; ++j)
    for (std::int64_t i = ci - kJump - 1; i <= ci + kJump + 1; ++i) {
      const RiverShape& sh = riverShape(i, j);
      if (!sh.river || wx < sh.x0 || wx > sh.x1 || wz < sh.z0 || wz > sh.z1) continue;
      double d2 = 1e18, tx = 0, tz = 0;
      polylineDistance(sh.px, sh.pz, sh.n, wx, wz, d2, tx, tz);
      const double d = std::sqrt(d2), hw = 0.5 * sh.width;
      cut = std::min(cut, channelProfile(d, hw, sh.depth, wall));
      if (d - hw < bestBank) {
        bestBank = d - hw;
        r.bank = bestBank;
        r.width = sh.width;
        r.flowX = tx;
        r.flowZ = tz;
      }
      if (!sh.delta) continue;
      // The delta's lobe: low, flat land out into the sea, its front ragged.
      const double ox = wx - sh.cx, oz = wz - sh.cz;
      const double u = (ox * sh.dx + oz * sh.dz) / (0.9 * sh.rd), v = (oz * sh.dx - ox * sh.dz) / (1.1 * sh.rd);
      const double q = std::sqrt(u * u + v * v) + 0.18 * noise::fbm(seed, kDelta + 1, wx / 900.0, wz / 900.0, 2);
      deltaS = std::max(deltaS, 1.0 - noise::smoothstep(0.65, 1.0, q));
      for (int k = 0; k < sh.nd; ++k) {
        double e2 = 1e18, ux = 0, uz = 0;
        polylineDistance(sh.qx[k], sh.qz[k], kDeltaPts, wx, wz, e2, ux, uz);
        const double dd = std::sqrt(e2), dhw = 0.5 * sh.dwidth;
        cut = std::min(cut, channelProfile(dd, dhw, sh.ddepth, wall));
        if (dd - dhw < bestBank) {
          bestBank = dd - dhw;
          r.bank = bestBank;
          r.width = sh.dwidth;
          r.flowX = ux;
          r.flowZ = uz;
        }
      }
    }
  // Never in the seaways.
  deltaS *= noise::smoothstep(1000.0, 5000.0, edge);
  if (deltaS > 0) {
    r.delta = deltaS;
    r.deltaLevel = 0.2 + 0.45 * noise::fbm(seed, kDelta, mx / 350.0, mz / 350.0, 2);
  }
  if (out) *out = r;
  return cut;
}

WorldGen::River WorldGen::river(double mx, double mz) const {
  River r;
  if (s_.generatorVersion < 5) return r;
  double c = 0, mask = 0, edge = 1e9;
  elevationM(mx, mz, &c, &mask, &edge);
  carveRivers(mx, mz, edge, mask, &r);
  return r;
}

}  // namespace pb::world
