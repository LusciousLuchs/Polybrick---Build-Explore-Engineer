#include "survival/Vessel.hpp"

#include <algorithm>
#include <cmath>
#include <deque>

namespace pb::survival {

namespace {

constexpr double kPi = 3.14159265358979323846;

DVec3 add(DVec3 a, DVec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
DVec3 sub(DVec3 a, DVec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
DVec3 mul(DVec3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(DVec3 a, DVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
DVec3 cross(DVec3 a, DVec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double len(DVec3 a) { return std::sqrt(dot(a, a)); }
DVec3 normalized(DVec3 a) {
  const double l = len(a);
  return l > 1e-12 ? mul(a, 1.0 / l) : DVec3{};
}

using M3 = double[3][3];

void quatMatrix(const Quat& q, M3 m) {
  const double xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
  const double xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
  m[0][0] = 1 - 2 * (yy + zz); m[0][1] = 2 * (xy - wz);     m[0][2] = 2 * (xz + wy);
  m[1][0] = 2 * (xy + wz);     m[1][1] = 1 - 2 * (xx + zz); m[1][2] = 2 * (yz - wx);
  m[2][0] = 2 * (xz - wy);     m[2][1] = 2 * (yz + wx);     m[2][2] = 1 - 2 * (xx + yy);
}

DVec3 mulM(const M3 m, DVec3 v) {
  return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
          m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
}

bool invert3(const M3 a, M3 out) {
  const double det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                     a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
  if (std::fabs(det) < 1e-12) return false;
  const double k = 1.0 / det;
  out[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) * k;
  out[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * k;
  out[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * k;
  out[1][0] = (a[1][2] * a[2][0] - a[1][0] * a[2][2]) * k;
  out[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * k;
  out[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * k;
  out[2][0] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) * k;
  out[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * k;
  out[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * k;
  return true;
}

// A part-local point (ticks, possibly fractional) turned by a lattice orientation.
DVec3 turn(Orientation o, DVec3 v) {
  const IVec3 ax = o.apply({1, 0, 0}), ay = o.apply({0, 1, 0}), az = o.apply({0, 0, 1});
  return {ax.x * v.x + ay.x * v.y + az.x * v.z, ax.y * v.x + ay.y * v.y + az.y * v.z, ax.z * v.x + ay.z * v.y + az.z * v.z};
}

DVec3 partPointM(const PartInstance& p, DVec3 ticks) {
  const DVec3 t = turn(p.rot, ticks);
  return {(p.pos.x + t.x) * kTickM, (p.pos.y + t.y) * kTickM, (p.pos.z + t.z) * kTickM};
}

DVec3 ivec(IVec3 v) { return {double(v.x), double(v.y), double(v.z)}; }

// A square sail's push from the wind, by the angle between where the boat heads and where the wind blows to (0 with
// the wind dead astern, 180 dead ahead): along the heading, and sideways (to leeward). It turns itself to make the
// most of it; it can't sail closer than about 60 degrees to the wind.
void sailCoefficients(double beta, double& drive, double& side) {
  static constexpr double kTable[][3] = {{0, 1.1, 0.0},    {60, 1.05, 0.35}, {90, 0.9, 0.5},
                                         {110, 0.45, 0.6}, {125, -0.05, 0.25}, {180, -0.15, 0.0}};
  for (int i = 0; i < 5; ++i)
    if (beta <= kTable[i + 1][0]) {
      const double u = (beta - kTable[i][0]) / (kTable[i + 1][0] - kTable[i][0]);
      drive = kTable[i][1] + (kTable[i + 1][1] - kTable[i][1]) * u;
      side = kTable[i][2] + (kTable[i + 1][2] - kTable[i][2]) * u;
      return;
    }
  drive = -0.15;
  side = 0;
}

constexpr double kCellVolume = Vessel::kCellWidthM * Vessel::kCellHeightM * Vessel::kCellWidthM;
constexpr std::int64_t kCellTicks = kTicksPerStud * kTicksPerPlate * kTicksPerStud;
constexpr double kStep = 1.0 / 240;           // seconds: the longest physics step
constexpr double kFloodEvery = 0.1;           // seconds between working out where water can get in
constexpr double kFillRate = 0.35, kDrainRate = 0.2;  // share of a cell a second
// The water's drag is gentler than a real hull of square bricks would feel, and the sails pull harder than real
// cloth: brick boats should get going, and crossing a seaway shouldn't take all evening.
constexpr double kFaceDrag = 0.35, kSkinDrag = 0.006, kLinearDrag = 100;
constexpr double kSailPower = 4.5;
constexpr double kFriction = 0.3;

}  // namespace

// ---- Quaternions ---------------------------------------------------------------------------------------------------

Quat quatMul(const Quat& a, const Quat& b) {
  return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

Quat quatNormalize(const Quat& q) {
  const double l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
  if (l < 1e-12) return {};
  return {q.w / l, q.x / l, q.y / l, q.z / l};
}

Quat quatAxisAngle(DVec3 axis, double a) {
  const double s = std::sin(a / 2);
  return {std::cos(a / 2), axis.x * s, axis.y * s, axis.z * s};
}

DVec3 quatRotate(const Quat& q, DVec3 v) {
  const DVec3 u{q.x, q.y, q.z};
  const DVec3 t = mul(cross(u, v), 2);
  return add(add(v, mul(t, q.w)), cross(u, t));
}

DVec3 quatUnrotate(const Quat& q, DVec3 v) { return quatRotate({q.w, -q.x, -q.y, -q.z}, v); }

double quatYaw(const Quat& q) {
  const DVec3 f = quatRotate(q, {0, 0, 1});
  return std::atan2(f.x, f.z);
}

// ---- Vessel --------------------------------------------------------------------------------------------------------

Vessel::Vessel(const PartLibrary& lib) : scene_(lib) { scene_.groundEnabled = false; }

DVec3 Vessel::toWorld(DVec3 l) const { return add(pos, quatRotate(rot, l)); }
DVec3 Vessel::toLocal(DVec3 w) const { return quatUnrotate(rot, sub(w, pos)); }
DVec3 Vessel::dirToWorld(DVec3 d) const { return quatRotate(rot, d); }
DVec3 Vessel::dirToLocal(DVec3 d) const { return quatUnrotate(rot, d); }
DVec3 Vessel::worldToTicks(DVec3 w) const { return mul(toLocal(w), 1.0 / kTickM); }
DVec3 Vessel::velocityAt(DVec3 w) const { return add(vel, cross(spin, sub(w, toWorld(com_)))); }

DVec3 Vessel::middle() const {
  return toWorld({(bounds_.min.x + bounds_.max.x) * 0.5 * kTickM, (bounds_.min.y + bounds_.max.y) * 0.5 * kTickM,
                  (bounds_.min.z + bounds_.max.z) * 0.5 * kTickM});
}

double Vessel::heading() const {
  const DVec3 f = forward();
  return std::atan2(f.x, f.z);
}

double Vessel::speed() const { return dot(vel, forward()); }

float Vessel::flooded() const {
  if (totalAir_ <= 0) return 0;
  double w = 0;
  for (const HullCell& c : cells_)
    if (c.air >= 0) w += c.airVol * fill_[std::size_t(c.air)];
  return float(w / totalAir_);
}

bool Vessel::capsized() const { return dirToWorld({0, 1, 0}).y < 0.25; }

void Vessel::right() {
  const DVec3 comW = toWorld(com_);
  const double localYaw = std::atan2(forward_.x, forward_.z);
  rot = quatAxisAngle({0, 1, 0}, heading() - localYaw);
  if (capsized()) rot = quatAxisAngle({0, 1, 0}, -localYaw);
  pos = sub(comW, quatRotate(rot, com_));
  vel = spin = {};
}

bool Vessel::hawse(DVec3& out, double* ropeM) const {
  if (!hasAnchor_) return false;
  out = toWorld(anchorHawse_);
  if (ropeM) *ropeM = anchorRope_;
  return true;
}

void Vessel::rebuild() {
  const PartLibrary& lib = scene_.library();
  stats_ = {};
  cols_.clear();
  cells_.clear();
  faces_.clear();
  oars_.clear();
  sails_.clear();
  fill_.clear();
  fillTarget_.clear();
  totalAir_ = 0;
  hasRudder_ = hasAnchor_ = false;
  forward_ = {0, 0, 1};
  invMass_ = 0;
  // Bounds of everything aboard.
  bool any = false;
  TickBox b{};
  auto grow = [&](const TickBox& t) {
    if (!any) b = t;
    b.min = {std::min(b.min.x, t.min.x), std::min(b.min.y, t.min.y), std::min(b.min.z, t.min.z)};
    b.max = {std::max(b.max.x, t.max.x), std::max(b.max.y, t.max.y), std::max(b.max.z, t.max.z)};
    any = true;
  };
  for (const PartInstance& p : scene_.parts()) grow(scene_.worldBounds(p));
  for (const VesselExtra& e : extras_) grow(e.box);
  bounds_ = b;
  if (!any) {
    nx_ = ny_ = nz_ = 0;
    kind_.clear();
    airOf_.clear();
    return;
  }
  // The grid: whole cells round the bounds, one more each way.
  gridMin_ = {floorDiv(b.min.x, kTicksPerStud) - 1, floorDiv(b.min.y, kTicksPerPlate) - 1, floorDiv(b.min.z, kTicksPerStud) - 1};
  const IVec3 gridMax{floorDiv(b.max.x + kTicksPerStud - 1, kTicksPerStud) + 1,
                      floorDiv(b.max.y + kTicksPerPlate - 1, kTicksPerPlate) + 1,
                      floorDiv(b.max.z + kTicksPerStud - 1, kTicksPerStud) + 1};
  nx_ = int(gridMax.x - gridMin_.x);
  ny_ = int(gridMax.y - gridMin_.y);
  nz_ = int(gridMax.z - gridMin_.z);
  const std::size_t n = std::size_t(nx_) * std::size_t(ny_) * std::size_t(nz_);
  std::vector<float> cover(n, 0.0f), partCover(n, 0.0f);
  std::vector<double> massOf(n, 0.0);
  auto spread = [&](const TickBox& box, double kg, double perTick, bool part) {
    for (std::int64_t cy = floorDiv(box.min.y, kTicksPerPlate); cy * kTicksPerPlate < box.max.y; ++cy)
      for (std::int64_t cz = floorDiv(box.min.z, kTicksPerStud); cz * kTicksPerStud < box.max.z; ++cz)
        for (std::int64_t cx = floorDiv(box.min.x, kTicksPerStud); cx * kTicksPerStud < box.max.x; ++cx) {
          const std::int64_t ox = std::min(box.max.x, (cx + 1) * kTicksPerStud) - std::max(box.min.x, cx * kTicksPerStud);
          const std::int64_t oy = std::min(box.max.y, (cy + 1) * kTicksPerPlate) - std::max(box.min.y, cy * kTicksPerPlate);
          const std::int64_t oz = std::min(box.max.z, (cz + 1) * kTicksPerStud) - std::max(box.min.z, cz * kTicksPerStud);
          if (ox <= 0 || oy <= 0 || oz <= 0) continue;
          const std::size_t i = std::size_t(gridIndex(int(cx - gridMin_.x), int(cy - gridMin_.y), int(cz - gridMin_.z)));
          const double ticks = double(ox * oy * oz);
          cover[i] += float(ticks / double(kCellTicks));
          if (part) partCover[i] += float(ticks / double(kCellTicks));
          massOf[i] += kg * ticks * perTick;
        }
  };
  for (const PartInstance& p : scene_.parts()) {
    const PartDef& d = lib.part(p.def);
    const double density = p.material < lib.materialCount() ? lib.material(p.material).density : 1.0;
    const double kg = d.massGrams / 1000.0 * kWorldScale * kWorldScale * kWorldScale * density / 1.05;
    double ticks = 0;
    for (const TickBox& s : d.solids) {
      const IVec3 sz = s.size();
      ticks += double(sz.x * sz.y * sz.z);
    }
    if (ticks <= 0) continue;
    for (const TickBox& s : d.solids) spread(place(s, p.rot, p.pos), kg, 1.0 / ticks, true);
    stats_.massKg += kg;
    // What it does.
    const PartFunction& f = d.function;
    if (f.kind == "rudder" && !hasRudder_ && p.rot.upright()) {
      hasRudder_ = true;
      forward_ = ivec(p.rot.apply({0, 0, 1}));
      rudderSide_ = ivec(p.rot.apply({1, 0, 0}));
      rudderTop_ = partPointM(p, f.a);
      rudderBottom_ = partPointM(p, f.b);
      rudderArea_ = f.area;
    } else if (f.kind == "oar") {
      oars_.push_back({partPointM(p, f.a), partPointM(p, f.b), 0});
    } else if (f.kind == "sail") {
      sails_.push_back({partPointM(p, f.a), f.area});
      stats_.sailArea += f.area;
    } else if (f.kind == "anchor" && !hasAnchor_) {
      hasAnchor_ = true;
      anchorHawse_ = partPointM(p, f.a);
      anchorRope_ = f.length;
    }
    if (f.kind == "rudder") ++stats_.rudders;
    if (f.kind == "anchor") ++stats_.anchors;
  }
  for (const VesselExtra& e : extras_) {
    const IVec3 sz = e.box.size();
    const double ticks = double(sz.x * sz.y * sz.z);
    if (ticks <= 0) continue;
    spread(e.box, e.kg, 1.0 / ticks, false);
    stats_.massKg += e.kg;
  }
  stats_.oars = int(oars_.size());
  stats_.sails = int(sails_.size());

  // Solid cells, then on each layer the empty cells walled in on it (the hull's insides).
  kind_.assign(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    cover[i] = std::min(cover[i], 1.0f);
    if (cover[i] >= 0.5f) kind_[i] = 1;
  }
  std::vector<std::uint8_t> reached(std::size_t(nx_) * std::size_t(nz_));
  std::vector<int> stack;
  for (int j = 0; j < ny_; ++j) {
    std::fill(reached.begin(), reached.end(), 0);
    stack.clear();
    for (int k = 0; k < nz_; ++k)
      for (int i = 0; i < nx_; ++i)
        if ((i == 0 || k == 0 || i == nx_ - 1 || k == nz_ - 1) && kind_[std::size_t(gridIndex(i, j, k))] != 1) {
          reached[std::size_t(k * nx_ + i)] = 1;
          stack.push_back(k * nx_ + i);
        }
    while (!stack.empty()) {
      const int c = stack.back();
      stack.pop_back();
      const int i = c % nx_, k = c / nx_;
      const int nb[4][2] = {{i + 1, k}, {i - 1, k}, {i, k + 1}, {i, k - 1}};
      for (const auto& q : nb) {
        if (q[0] < 0 || q[1] < 0 || q[0] >= nx_ || q[1] >= nz_) continue;
        const int qc = q[1] * nx_ + q[0];
        if (reached[std::size_t(qc)] || kind_[std::size_t(gridIndex(q[0], j, q[1]))] == 1) continue;
        reached[std::size_t(qc)] = 1;
        stack.push_back(qc);
      }
    }
    for (int k = 0; k < nz_; ++k)
      for (int i = 0; i < nx_; ++i) {
        const std::size_t g = std::size_t(gridIndex(i, j, k));
        if (kind_[g] == 0 && !reached[std::size_t(k * nx_ + i)]) kind_[g] = 2;
      }
  }
  // The insides as the parts alone wall them in (whatever stands inside), and the top of them in each column: where
  // the sea's surface mustn't be drawn.
  lids_.clear();
  {
    std::vector<int> top(std::size_t(nx_) * std::size_t(nz_), -1);
    for (int j = 0; j < ny_; ++j) {
      std::fill(reached.begin(), reached.end(), 0);
      stack.clear();
      auto open = [&](int i, int k) { return partCover[std::size_t(gridIndex(i, j, k))] < 0.5f; };
      for (int k = 0; k < nz_; ++k)
        for (int i = 0; i < nx_; ++i)
          if ((i == 0 || k == 0 || i == nx_ - 1 || k == nz_ - 1) && open(i, k)) {
            reached[std::size_t(k * nx_ + i)] = 1;
            stack.push_back(k * nx_ + i);
          }
      while (!stack.empty()) {
        const int c = stack.back();
        stack.pop_back();
        const int i = c % nx_, k = c / nx_;
        const int nb[4][2] = {{i + 1, k}, {i - 1, k}, {i, k + 1}, {i, k - 1}};
        for (const auto& q : nb) {
          if (q[0] < 0 || q[1] < 0 || q[0] >= nx_ || q[1] >= nz_) continue;
          const int qc = q[1] * nx_ + q[0];
          if (reached[std::size_t(qc)] || !open(q[0], q[1])) continue;
          reached[std::size_t(qc)] = 1;
          stack.push_back(qc);
        }
      }
      for (int k = 0; k < nz_; ++k)
        for (int i = 0; i < nx_; ++i)
          if (open(i, k) && !reached[std::size_t(k * nx_ + i)]) top[std::size_t(k * nx_ + i)] = j;
    }
    for (int k = 0; k < nz_; ++k)
      for (int i = 0; i < nx_; ++i)
        if (const int j = top[std::size_t(k * nx_ + i)]; j >= 0) {
          const std::int64_t y = (gridMin_.y + j + 1) * kTicksPerPlate;
          lids_.push_back({{(gridMin_.x + i) * kTicksPerStud, y, (gridMin_.z + k) * kTicksPerStud},
                           {(gridMin_.x + i + 1) * kTicksPerStud, y, (gridMin_.z + k + 1) * kTicksPerStud}});
        }
  }
  ++revision_;
  airOf_.assign(n, -1);
  auto centre = [&](int i, int j, int k) {
    return DVec3{(double(gridMin_.x + i) + 0.5) * kCellWidthM, (double(gridMin_.y + j) + 0.5) * kCellHeightM,
                 (double(gridMin_.z + k) + 0.5) * kCellWidthM};
  };
  // Columns of cells that weigh or float something, lowest first.
  for (int k = 0; k < nz_; ++k)
    for (int i = 0; i < nx_; ++i) {
      Column col;
      const DVec3 c0 = centre(i, 0, k);
      col.x = c0.x;
      col.z = c0.z;
      col.gi = i;
      col.gk = k;
      col.first = int(cells_.size());
      for (int j = 0; j < ny_; ++j) {
        const std::size_t g = std::size_t(gridIndex(i, j, k));
        if (cover[g] <= 0.001f && kind_[g] != 2) continue;
        HullCell hc;
        hc.y = centre(i, j, k).y;
        hc.solidVol = float(cover[g] * kCellVolume);
        if (kind_[g] == 2) {
          hc.airVol = float((1.0 - cover[g]) * kCellVolume);
          hc.air = int(fill_.size());
          airOf_[g] = hc.air;
          fill_.push_back(0);
          fillTarget_.push_back(0);
          totalAir_ += hc.airVol;
        }
        if (!col.hasBottom && cover[g] >= 0.25f) {
          col.hasBottom = true;
          col.bottom = hc.y - kCellHeightM / 2;
        }
        cells_.push_back(hc);
        stats_.displacementKg += (hc.solidVol + hc.airVol) * kWaterDensity;
      }
      col.count = int(cells_.size()) - col.first;
      if (col.count > 0) cols_.push_back(col);
    }
  // Faces open to the water outside.
  for (int j = 0; j < ny_; ++j)
    for (int k = 0; k < nz_; ++k)
      for (int i = 0; i < nx_; ++i) {
        if (kind_[std::size_t(gridIndex(i, j, k))] != 1) continue;
        const int dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (const auto& d : dirs) {
          const int a = i + d[0], bj = j + d[1], c = k + d[2];
          if (a < 0 || bj < 0 || c < 0 || a >= nx_ || bj >= ny_ || c >= nz_) continue;
          if (kind_[std::size_t(gridIndex(a, bj, c))] != 0) continue;
          Face f;
          f.n = {double(d[0]), double(d[1]), double(d[2])};
          const DVec3 cc = centre(i, j, k);
          f.c = add(cc, {d[0] * kCellWidthM / 2, d[1] * kCellHeightM / 2, d[2] * kCellWidthM / 2});
          f.area = float(d[1] != 0 ? kCellWidthM * kCellWidthM : kCellWidthM * kCellHeightM);
          f.col = k * nx_ + i;
          faces_.push_back(f);
        }
      }

  // Mass, centre of mass and inertia.
  double m = 0;
  DVec3 c{};
  for (int k = 0; k < nz_; ++k)
    for (int j = 0; j < ny_; ++j)
      for (int i = 0; i < nx_; ++i) {
        const double mm = massOf[std::size_t(gridIndex(i, j, k))];
        if (mm <= 0) continue;
        m += mm;
        c = add(c, mul(centre(i, j, k), mm));
      }
  if (m <= 0) {
    m = 1;
    c = centre(nx_ / 2, ny_ / 2, nz_ / 2);
  } else {
    c = mul(c, 1.0 / m);
  }
  stats_.massKg = m;
  com_ = c;
  invMass_ = 1.0 / m;
  for (auto& row : inertia_) row[0] = row[1] = row[2] = 0;
  for (int k = 0; k < nz_; ++k)
    for (int j = 0; j < ny_; ++j)
      for (int i = 0; i < nx_; ++i) {
        const double mm = massOf[std::size_t(gridIndex(i, j, k))];
        if (mm <= 0) continue;
        const DVec3 r = sub(centre(i, j, k), c);
        const double rr = dot(r, r);
        const double v[3] = {r.x, r.y, r.z};
        for (int a = 0; a < 3; ++a)
          for (int bb = 0; bb < 3; ++bb) inertia_[a][bb] += mm * ((a == bb ? rr : 0.0) - v[a] * v[bb]);
      }
  for (int a = 0; a < 3; ++a) inertia_[a][a] += m * 0.05;  // no thinner than a few centimetres in any direction
  if (!invert3(inertia_, invInertia_))
    for (int a = 0; a < 3; ++a)
      for (int bb = 0; bb < 3; ++bb) invInertia_[a][bb] = a == bb ? 1.0 / inertia_[a][a] : 0.0;

  const DVec3 left = cross({0, 1, 0}, forward_);
  for (Oar& o : oars_) o.side = dot(sub(o.pivot, com_), left) >= 0 ? 1.0 : -1.0;
  const DVec3 ext{(b.max.x - b.min.x) * kTickM, (b.max.y - b.min.y) * kTickM, (b.max.z - b.min.z) * kTickM};
  radius_ = len(ext) / 2;
  int bottoms = 0;
  for (const Column& col : cols_) bottoms += col.hasBottom;
  // Resting on the ground: sinks a few centimetres in with a third of its underside down.
  groundStiffness_ = m * kGravity / (0.04 * std::max(1.0, 0.3 * bottoms));
  groundDamping_ = 1.4 * std::sqrt(groundStiffness_ * m / std::max(1, bottoms));
  gridSurface_.assign(std::size_t(nx_) * std::size_t(nz_), -1e9);
  colGround_.assign(cols_.size(), -1e9);
  colNormal_.assign(cols_.size(), {0, 1, 0});
  floodClock_ = 1e9;
}

void Vessel::flood(double dt) {
  floodClock_ += dt;
  if (floodClock_ >= kFloodEvery && !fill_.empty()) {
    floodClock_ = 0;
    // Water gets in from outside through empty cells under the surface.
    const std::size_t n = kind_.size();
    std::vector<std::uint8_t> wet(n, 0);
    std::deque<int> q;
    // How much of each cell is under the surface (0 when its bottom is above it).
    auto under = [&](int i, int j, int k) {
      const DVec3 w = toWorld({(double(gridMin_.x + i) + 0.5) * kCellWidthM, (double(gridMin_.y + j) + 0.5) * kCellHeightM,
                               (double(gridMin_.z + k) + 0.5) * kCellWidthM});
      return std::clamp((gridSurface_[std::size_t(k * nx_ + i)] - w.y) / kCellHeightM + 0.5, 0.0, 1.0);
    };
    std::vector<float> level(n, 0.0f);
    for (int j = 0; j < ny_; ++j)
      for (int k = 0; k < nz_; ++k)
        for (int i = 0; i < nx_; ++i) {
          const int g = gridIndex(i, j, k);
          if (kind_[std::size_t(g)] != 0) continue;
          const double u = under(i, j, k);
          if (u <= 0) continue;
          wet[std::size_t(g)] = 1;
          level[std::size_t(g)] = float(u);
          q.push_back(g);
        }
    while (!q.empty()) {
      const int g = q.front();
      q.pop_front();
      const int i = g % nx_, k = (g / nx_) % nz_, j = g / (nx_ * nz_);
      const int nb[6][3] = {{i + 1, j, k}, {i - 1, j, k}, {i, j + 1, k}, {i, j - 1, k}, {i, j, k + 1}, {i, j, k - 1}};
      for (const auto& c : nb) {
        if (c[0] < 0 || c[1] < 0 || c[2] < 0 || c[0] >= nx_ || c[1] >= ny_ || c[2] >= nz_) continue;
        const int h = gridIndex(c[0], c[1], c[2]);
        if (wet[std::size_t(h)] || kind_[std::size_t(h)] == 1) continue;
        const double u = under(c[0], c[1], c[2]);
        if (u <= 0) continue;
        wet[std::size_t(h)] = 1;
        level[std::size_t(h)] = float(u);
        q.push_back(h);
      }
    }
    for (std::size_t g = 0; g < n; ++g)
      if (airOf_[g] >= 0) fillTarget_[std::size_t(airOf_[g])] = wet[g] ? level[g] : 0.0f;
  }
  for (std::size_t a = 0; a < fill_.size(); ++a) {
    const float target = fillTarget_[a];
    if (fill_[a] < target) fill_[a] = std::min(target, fill_[a] + float(kFillRate * dt));
    else fill_[a] = std::max(target, fill_[a] - float(kDrainRate * dt));
  }
}

void Vessel::step(float dtIn, double t, const VesselEnv& env, std::span<const VesselLoad> loads) {
  if (cols_.empty()) return;
  const double dt = std::min(double(dtIn), 0.1);
  if (dt <= 0) return;
  const DVec3 mid = middle();
  float swell = 0;
  DVec3 current{};
  env.water(mid.x, mid.z, swell, current);
  const DVec3 wind = env.wind(t);
  // The water's surface over each column of the grid, and the ground under each column of the hull, for this frame.
  for (int k = 0; k < nz_; ++k)
    for (int i = 0; i < nx_; ++i) {
      const DVec3 w = toWorld({(double(gridMin_.x + i) + 0.5) * kCellWidthM, com_.y, (double(gridMin_.z + k) + 0.5) * kCellWidthM});
      gridSurface_[std::size_t(k * nx_ + i)] = env.surface(w.x, w.z, t, swell);
    }
  for (std::size_t c = 0; c < cols_.size(); ++c) {
    if (!cols_[c].hasBottom) continue;
    const DVec3 p = toWorld({cols_[c].x, cols_[c].bottom, cols_[c].z});
    const double g = env.ground(p.x, p.z, p.y);
    colGround_[c] = g;
    colNormal_[c] = {0, 1, 0};
    // Well into the ground: up against a bank rather than resting on the bottom, so push away from it.
    if (g - p.y > 0.15) {
      const double d = kCellWidthM;
      const double gx = env.ground(p.x + d, p.z, g + 0.3) - env.ground(p.x - d, p.z, g + 0.3);
      const double gz = env.ground(p.x, p.z + d, g + 0.3) - env.ground(p.x, p.z - d, g + 0.3);
      colNormal_[c] = normalized({-gx / (2 * d), 1, -gz / (2 * d)});
    }
  }
  flood(dt);
  const int steps = std::max(1, int(std::ceil(dt / kStep)));
  const double h = dt / steps;
  for (int s = 0; s < steps; ++s) substep(h, loads, current, wind);
  collide(env);
}

void Vessel::substep(double h, std::span<const VesselLoad> loads, DVec3 current, DVec3 wind) {
  M3 R;
  quatMatrix(rot, R);
  const DVec3 up{R[0][1], R[1][1], R[2][1]};
  const DVec3 comW = toWorld(com_);
  const double M = stats_.massKg;
  DVec3 F{0, -M * kGravity, 0}, T{};
  auto push = [&](DVec3 at, DVec3 f) {
    F = add(F, f);
    T = add(T, cross(sub(at, comW), f));
  };
  auto pointVel = [&](DVec3 p) { return add(vel, cross(spin, sub(p, comW))); };
  auto surfaceAtLocal = [&](DVec3 local) {
    const int i = std::clamp(int(std::floor(local.x / kCellWidthM) - gridMin_.x), 0, nx_ - 1);
    const int k = std::clamp(int(std::floor(local.z / kCellWidthM) - gridMin_.z), 0, nz_ - 1);
    return gridSurface_[std::size_t(k * nx_ + i)];
  };

  // Buoyancy, a column at a time: every cell under the surface pushes up by the water it keeps out.
  double under = 0, total = 0;
  for (const Column& col : cols_) {
    const DVec3 base = toWorld({col.x, 0, col.z});
    const double s = gridSurface_[std::size_t(col.gk * nx_ + col.gi)];
    double s0 = 0, s1 = 0;
    for (int c = col.first; c < col.first + col.count; ++c) {
      const HullCell& hc = cells_[std::size_t(c)];
      total += hc.solidVol + hc.airVol;
      const double wy = base.y + up.y * hc.y;
      const double frac = std::clamp((s - wy) / kCellHeightM + 0.5, 0.0, 1.0);
      if (frac <= 0) {
        if (up.y > 0) {
          for (int r = c + 1; r < col.first + col.count; ++r) total += cells_[std::size_t(r)].solidVol + cells_[std::size_t(r)].airVol;
          break;
        }
        continue;
      }
      // The part of the cell under the surface keeps water out, but for whatever water has got into it (from the
      // bottom up).
      const double dry = hc.air >= 0 ? std::max(0.0, frac - double(fill_[std::size_t(hc.air)])) : 0.0;
      const double vol = hc.solidVol * frac + hc.airVol * dry;
      const double f = kWaterDensity * kGravity * vol;
      under += vol;
      s0 += f;
      s1 += hc.y * f;
    }
    if (s0 > 0) {
      F.y += s0;
      T = add(T, add(cross(sub(base, comW), {0, s0, 0}), cross(up, {0, s1, 0})));
    }
  }
  submerged_ = total > 0 ? under / total : 0;

  // Weight aboard.
  for (const VesselLoad& l : loads) push(l.pos, {0, -l.kg * kGravity, 0});

  // The water's drag on the faces outside: pressure on those pushing into it, friction along the rest.
  for (const Face& f : faces_) {
    const DVec3 p = toWorld(f.c);
    const double depth = gridSurface_[std::size_t(f.col)] - p.y;
    if (depth <= -kCellHeightM) continue;
    const double wet = std::clamp(depth / kCellHeightM + 0.5, 0.0, 1.0);
    if (wet <= 0) continue;
    const double area = f.area * wet;
    const DVec3 n = mulM(R, f.n);
    const DVec3 v = sub(pointVel(p), current);
    const double vn = dot(v, n);
    double press = kLinearDrag * area * vn;
    if (vn > 0) press += 0.5 * kWaterDensity * kFaceDrag * area * vn * vn;
    const DVec3 vt = sub(v, mul(n, vn));
    const DVec3 force = sub(mul(n, -press), mul(vt, 0.5 * kWaterDensity * kSkinDrag * area * len(vt)));
    push(p, force);
  }

  // The rudder: a blade in the water behind, turned by the tiller. Only what's under the surface works.
  if (hasRudder_) {
    const DVec3 top = toWorld(rudderTop_), bottom = toWorld(rudderBottom_);
    const double s = surfaceAtLocal(rudderTop_);
    const double wet = top.y > bottom.y ? std::clamp((s - bottom.y) / (top.y - bottom.y), 0.0, 1.0) : 0.0;
    if (wet > 0.02) {
      const DVec3 p = add(bottom, mul(sub(top, bottom), wet / 2));  // the middle of the wet part
      const double delta = -double(helm.rudder) * kRudderTurn;
      const DVec3 nl = add(mul(rudderSide_, std::cos(delta)), mul(forward_, std::sin(delta)));
      const DVec3 n = mulM(R, nl);
      const DVec3 v = sub(pointVel(p), current);
      const double sp = len(v);
      if (sp > 1e-4) {
        const double sa = dot(v, n) / sp;
        const double cn = (sa < 0 ? -1.0 : 1.0) * std::min(2 * kPi * std::fabs(sa), 1.0 + 0.4 * std::fabs(sa));
        push(p, mul(n, -0.5 * kWaterDensity * rudderArea_ * wet * sp * sp * cn));
      }
    }
  }

  const DVec3 fwd = normalized(DVec3{mulM(R, forward_).x, 0, mulM(R, forward_).z});

  // Oars: one person rows, the effort shared among the oars that reach the water. Turning, the oars on one side pull
  // and the other side's back water.
  if (!oars_.empty() && (helm.row != 0 || helm.rudder != 0)) {
    std::vector<int> reach;
    for (std::size_t i = 0; i < oars_.size(); ++i) {
      const DVec3 p = toWorld(oars_[i].pivot);
      if (p.y - surfaceAtLocal(oars_[i].blade) <= kOarReach || aground_) reach.push_back(int(i));
    }
    if (!reach.empty()) {
      const double v = dot(vel, fwd);
      const double fade = std::clamp(1.0 - std::fabs(v) / 7.0, 0.0, 1.0);  // you can't pull faster than the stroke
      // Each oar pulls at its oarlock as if the boat sat level, so a heel doesn't make one side's oars pull harder.
      const Quat level = quatAxisAngle({0, 1, 0}, std::atan2(fwd.x, fwd.z) - std::atan2(forward_.x, forward_.z));
      for (int i : reach) {
        const Oar& o = oars_[std::size_t(i)];
        const double share = std::clamp(double(helm.row) + o.side * double(helm.rudder) * (helm.row != 0 ? 0.6 : 1.0), -1.0, 1.0);
        const double slow = (share > 0) == (v > 0) ? fade : 1.0;
        push(add(comW, quatRotate(level, sub(o.pivot, com_))), mul(fwd, kRowForce * share * slow / double(reach.size())));
      }
    }
  }

  // Sails, when set: a square sail turns itself to make the most of the wind it feels.
  if (helm.sails && !sails_.empty() && len(fwd) > 0.5) {
    for (const Sail& s : sails_) {
      const DVec3 p = toWorld(s.centre);
      DVec3 va = sub(wind, pointVel(p));
      va.y = 0;
      const double speedA = len(va);
      if (speedA < 0.05) continue;
      const DVec3 d = mul(va, 1.0 / speedA);
      const double cb = std::clamp(dot(fwd, d), -1.0, 1.0);
      double drive = 0, side = 0;
      sailCoefficients(std::acos(cb) * 180.0 / kPi, drive, side);
      const DVec3 lee = normalized(sub(d, mul(fwd, cb)));
      const double q = 0.5 * kAirDensity * s.area * speedA * speedA;
      // The extra pull goes into the drive alone: the push sideways, which heels the boat, is as real wind gives.
      // The drive pulls along the line through the middle of its weight, seen from above, at the sail's height: a
      // mast a stud off the middle (as one has to be on a hull an even number of studs wide), or a boat heeled by
      // what's aboard, doesn't slew round off the wind. The push sideways works where the sail is, so a sail well
      // forward lets the bow fall away downwind.
      const DVec3 along = mul(fwd, dot(sub(p, comW), fwd));
      push({comW.x + along.x, p.y, comW.z + along.z}, mul(fwd, q * drive * (drive > 0 ? kSailPower : 1.0)));
      push(p, mul(lee, q * side));
    }
  }

  // The anchor's line: slack within a few metres, then it pulls the boat back towards where the anchor lies.
  if (anchored && hasAnchor_) {
    const DVec3 hp = toWorld(anchorHawse_);
    DVec3 d = sub(anchorAt, hp);
    const double depth = std::max(0.0, hp.y - anchorAt.y);
    d.y = 0;
    const double dist = len(d);
    const double scope = std::sqrt(std::max(0.0, anchorRope_ * anchorRope_ - depth * depth));
    const double slack = std::min(scope, 3.0);
    if (dist > slack) {
      const double k = 1500 + 3 * M;
      DVec3 vh = pointVel(hp);
      vh.y = 0;
      const DVec3 dir = mul(d, 1.0 / dist);
      const double pull = k * (dist - slack) + 2 * std::sqrt(k * M) * 0.5 * std::max(0.0, -dot(vh, dir));
      push(hp, mul(dir, pull));
    }
  }

  // Resting on the ground (or on something built): springy contact with friction, under each column.
  bool touching = false;
  for (std::size_t c = 0; c < cols_.size(); ++c) {
    const Column& col = cols_[c];
    if (!col.hasBottom) continue;
    const DVec3 p = toWorld({col.x, col.bottom, col.z});
    const double pen = colGround_[c] - p.y;
    if (pen <= 0) continue;
    touching = true;
    const DVec3 n = colNormal_[c];
    const DVec3 v = pointVel(p);
    const double vn = dot(v, n);
    double fn = groundStiffness_ * std::min(pen, 0.5) - groundDamping_ * vn;
    if (fn <= 0) continue;
    const DVec3 vt = sub(v, mul(n, vn));
    const double vtl = len(vt);
    DVec3 force = mul(n, fn);
    if (vtl > 1e-6) {
      const double share = M / std::max<std::size_t>(1, cols_.size());
      const double fr = std::min(kFriction * fn, share * vtl / h * 0.5);
      force = sub(force, mul(vt, fr / vtl));
    }
    push(p, force);
  }
  aground_ = touching;

  // Move: semi-implicit Euler.
  vel = add(vel, mul(F, invMass_ * h));
  // World inverse inertia: R I^-1 R^T.
  const DVec3 tl = quatUnrotate(rot, T);
  const DVec3 al = mulM(invInertia_, tl);
  spin = add(spin, mul(quatRotate(rot, al), h));
  // A little damping from the air, so nothing spins for ever.
  vel = mul(vel, 1.0 - 0.02 * h);
  spin = mul(spin, 1.0 - 0.3 * h);
  const DVec3 newCom = add(comW, mul(vel, h));
  const Quat w{0, spin.x, spin.y, spin.z};
  Quat dq = quatMul(w, rot);
  rot = quatNormalize({rot.w + 0.5 * h * dq.w, rot.x + 0.5 * h * dq.x, rot.y + 0.5 * h * dq.y, rot.z + 0.5 * h * dq.z});
  pos = sub(newCom, quatRotate(rot, com_));
}

// Running into something built (a dock, a pier's posts): the hull stops moving into it.
void Vessel::collide(const VesselEnv& env) {
  DVec3 sum{};
  int hits = 0;
  for (const Face& f : faces_) {
    if (std::fabs(f.n.y) > 0.5) continue;
    const DVec3 p = toWorld(add(f.c, mul(f.n, 0.04)));
    if (!env.blocked(p)) continue;
    sum = add(sum, dirToWorld(f.n));
    ++hits;
  }
  if (!hits) return;
  sum.y = 0;
  const DVec3 n = normalized(sum);
  if (len(n) < 0.5) return;
  const double vn = dot(vel, n);
  if (vn > 0) vel = sub(vel, mul(n, vn * 1.1));
  spin = mul(spin, 0.6);
  pos = sub(pos, mul(n, 0.01));
}

}  // namespace pb::survival
