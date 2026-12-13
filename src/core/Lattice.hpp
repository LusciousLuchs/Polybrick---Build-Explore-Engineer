// The brick lattice: units, world scale, chunk addressing and the 24 axis-aligned orientations.
// See docs/ARCHITECTURE.md, section 1.
#pragma once

#include <array>
#include <cstdint>

namespace pb {

// ---- Units -------------------------------------------------------------------------------------------------------
// A tick is the smallest lattice step: 0.8 mm at toy scale. A stud is 10 ticks and a plate is 4. The grid is the same
// in every direction, so a part turned onto its side still lands on whole ticks. Every connection point is a whole
// number of ticks too: stud centres sit half a stud (5 ticks) in from a part's edge, and offset parts such as jumper
// plates shift them by another half stud.
inline constexpr std::int64_t kTicksPerStud = 10;
inline constexpr std::int64_t kTicksPerPlate = 4;
inline constexpr int kPlatesPerBrick = 3;

inline constexpr double kToyTickMm = 0.8;     // part models in art/bricks are built at toy scale
inline constexpr double kWorldScale = 37.5;   // toy millimetres to game millimetres
inline constexpr double kTickM = kToyTickMm * kWorldScale / 1000.0;  // 0.03 m
inline constexpr double kStudM = kTickM * kTicksPerStud;              // 0.30 m
inline constexpr double kPlateM = kTickM * kTicksPerPlate;            // 0.12 m

// Terrain is stored in cells of 1 stud x 1 plate x 1 stud, grouped into sections of 64 x 64 x 64 cells.
// A chunk is one column of sections: 64 x 64 studs (19.2 m x 19.2 m).
inline constexpr int kSectionCells = 64;

// ---- Integer helpers ---------------------------------------------------------------------------------------------
constexpr std::int64_t floorDiv(std::int64_t a, std::int64_t b) {
  std::int64_t q = a / b;
  return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
constexpr std::int64_t floorMod(std::int64_t a, std::int64_t b) { return a - floorDiv(a, b) * b; }

struct IVec3 {
  std::int64_t x = 0, y = 0, z = 0;
  constexpr bool operator==(const IVec3&) const = default;
  constexpr IVec3 operator+(const IVec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  constexpr IVec3 operator-(const IVec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
};

struct DVec3 {
  double x = 0, y = 0, z = 0;
};

// ---- Ticks and metres --------------------------------------------------------------------------------------------
constexpr DVec3 toMeters(IVec3 ticks) { return {ticks.x * kTickM, ticks.y * kTickM, ticks.z * kTickM}; }

constexpr std::int64_t roundToTick(double meters) {
  double t = meters / kTickM;
  return static_cast<std::int64_t>(t < 0 ? t - 0.5 : t + 0.5);
}
constexpr IVec3 nearestTick(DVec3 m) { return {roundToTick(m.x), roundToTick(m.y), roundToTick(m.z)}; }

// ---- Terrain cells and sections ----------------------------------------------------------------------------------
// A cell coordinate counts studs on X and Z and plates on Y.
struct Cell {
  std::int64_t x = 0, y = 0, z = 0;
  constexpr bool operator==(const Cell&) const = default;
};
struct SectionCoord {
  std::int64_t x = 0, y = 0, z = 0;
  constexpr bool operator==(const SectionCoord&) const = default;
};
struct LocalCell {
  int x = 0, y = 0, z = 0;
  constexpr bool operator==(const LocalCell&) const = default;
};

// The minimum corner of a cell, in ticks.
constexpr IVec3 ticksOf(Cell c) { return {c.x * kTicksPerStud, c.y * kTicksPerPlate, c.z * kTicksPerStud}; }
// The cell that contains a tick position.
constexpr Cell cellContaining(IVec3 t) {
  return {floorDiv(t.x, kTicksPerStud), floorDiv(t.y, kTicksPerPlate), floorDiv(t.z, kTicksPerStud)};
}

constexpr SectionCoord sectionOf(Cell c) {
  return {floorDiv(c.x, kSectionCells), floorDiv(c.y, kSectionCells), floorDiv(c.z, kSectionCells)};
}
constexpr LocalCell localOf(Cell c) {
  return {static_cast<int>(floorMod(c.x, kSectionCells)), static_cast<int>(floorMod(c.y, kSectionCells)),
          static_cast<int>(floorMod(c.z, kSectionCells))};
}
constexpr Cell cellOf(SectionCoord s, LocalCell l) {
  return {s.x * kSectionCells + l.x, s.y * kSectionCells + l.y, s.z * kSectionCells + l.z};
}
// Index into a section's 64^3 cell array. X varies fastest, then Z, then Y, so one layer of a section is contiguous.
constexpr int localIndex(LocalCell l) { return l.x + kSectionCells * (l.z + kSectionCells * l.y); }

// ---- Orientations ------------------------------------------------------------------------------------------------
namespace detail {
using Mat3 = std::array<std::array<std::int64_t, 3>, 3>;

// Every signed permutation matrix with determinant +1, identity first.
constexpr std::array<Mat3, 24> buildOrientations() {
  std::array<Mat3, 24> out{};
  constexpr int perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
  int n = 0;
  for (const auto& p : perms)
    for (int signs = 0; signs < 8; ++signs) {
      Mat3 m{};
      for (int r = 0; r < 3; ++r) m[r][p[r]] = (signs >> r & 1) ? -1 : 1;
      std::int64_t det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
                         m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                         m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
      if (det == 1) out[n++] = m;
    }
  return out;
}
inline constexpr std::array<Mat3, 24> kOrientations = buildOrientations();
}  // namespace detail

enum class Axis : std::uint8_t { X, Y, Z };

// One of the 24 rotations that map lattice axes onto lattice axes. Index 0 is the identity.
// Rotations are right-handed: about(Axis::Y, 1) turns +X into -Z and +Z into +X.
class Orientation {
 public:
  static constexpr int kCount = 24;

  constexpr Orientation() = default;
  static constexpr Orientation fromIndex(int i) { return Orientation(static_cast<std::uint8_t>(i)); }
  static constexpr Orientation about(Axis axis, int quarterTurns);
  static constexpr Orientation yaw(int quarterTurns) { return about(Axis::Y, quarterTurns); }

  constexpr int index() const { return idx_; }
  constexpr IVec3 apply(IVec3 v) const {
    const auto& m = table()[idx_];
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
  }
  // (a * b).apply(v) == a.apply(b.apply(v)): b first, then a.
  constexpr Orientation operator*(Orientation b) const {
    const auto& A = table()[idx_];
    const auto& B = table()[b.idx_];
    Mat m{};
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) m[r][c] = A[r][0] * B[0][c] + A[r][1] * B[1][c] + A[r][2] * B[2][c];
    return Orientation(find(m));
  }
  constexpr Orientation inverse() const {
    const auto& A = table()[idx_];
    Mat m{};
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) m[r][c] = A[c][r];  // a rotation's inverse is its transpose
    return Orientation(find(m));
  }
  // True if the part keeps its top facing up (one of the four yaw turns).
  constexpr bool upright() const { return apply({0, 1, 0}) == IVec3{0, 1, 0}; }

  constexpr bool operator==(const Orientation&) const = default;

 private:
  using Mat = detail::Mat3;
  static constexpr const std::array<Mat, kCount>& table() { return detail::kOrientations; }
  constexpr explicit Orientation(std::uint8_t i) : idx_(i < kCount ? i : 0) {}

  static constexpr std::uint8_t find(const Mat& m) {
    for (int i = 0; i < kCount; ++i)
      if (table()[i] == m) return static_cast<std::uint8_t>(i);
    return 0;
  }

  std::uint8_t idx_ = 0;
};

constexpr Orientation Orientation::about(Axis axis, int quarterTurns) {
  int q = static_cast<int>(floorMod(quarterTurns, 4));
  // One right-handed quarter turn about each axis.
  Mat m{};
  switch (axis) {
    case Axis::X: m = {{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}}; break;
    case Axis::Y: m = {{{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}}}; break;
    case Axis::Z: m = {{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}}; break;
  }
  Orientation step(find(m)), out;
  for (int i = 0; i < q; ++i) out = step * out;
  return out;
}

// ---- Boxes -------------------------------------------------------------------------------------------------------
// A half-open box of ticks: it covers min.x <= x < max.x, and the same on Y and Z.
struct TickBox {
  IVec3 min, max;
  constexpr IVec3 size() const { return max - min; }
  constexpr bool operator==(const TickBox&) const = default;
};

// The box a part occupies after turning it by `o` about its local origin and moving it to `at`.
constexpr TickBox place(const TickBox& local, Orientation o, IVec3 at) {
  IVec3 a = o.apply(local.min), b = o.apply(local.max);
  auto lo = [](std::int64_t p, std::int64_t q) { return p < q ? p : q; };
  auto hi = [](std::int64_t p, std::int64_t q) { return p < q ? q : p; };
  return {IVec3{lo(a.x, b.x), lo(a.y, b.y), lo(a.z, b.z)} + at, IVec3{hi(a.x, b.x), hi(a.y, b.y), hi(a.z, b.z)} + at};
}

// The box of a brick-family part `studsX` x `studsZ` studs and `plates` plates tall, sitting on its local origin.
constexpr TickBox partBox(int studsX, int studsZ, int plates) {
  return {{0, 0, 0}, {studsX * kTicksPerStud, plates * kTicksPerPlate, studsZ * kTicksPerStud}};
}

}  // namespace pb
