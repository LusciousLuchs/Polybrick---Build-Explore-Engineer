// A vessel: a hull the player built from bricks, launched to float as one rigid body. Its parts sit in a lattice of
// their own that floats, pitches and rolls on the water, so building on a boat works as building anywhere else.
//
// The hull is worked out from its parts in cells of a stud by a plate by a stud (rebuild()):
//   - every cell's share of solid parts displaces water and carries weight (by the parts' materials and mass);
//   - empty cells walled in on their own layer are the hull's insides: dry, they displace water too. Water gets in
//     where it can reach them from outside below the waterline (a hole, or the gunwale dipping under), filling them
//     over a few seconds and draining again when it can run out. A swamped wooden boat still floats, low;
//   - the faces open to the water outside take the water's drag, so a long hull runs straight and resists going
//     sideways, and a short, wide one turns on the spot.
// The rudder steers (and says which way is forward), oars row, sails catch the wind, an anchor holds. Weight aboard
// (the player, stations) heels it. It rests on the ground and on built things in the shallows.
//
// No rendering, no input: the world (or a test) hands it a VesselEnv and steps it.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "core/assembly/Scene.hpp"

namespace pb::survival {

// ---- Small rigid-body maths ----------------------------------------------------------------------------------------
struct Quat {
  double w = 1, x = 0, y = 0, z = 0;
};
Quat quatMul(const Quat& a, const Quat& b);
Quat quatNormalize(const Quat& q);
Quat quatAxisAngle(DVec3 axis, double radians);  // axis must be a unit vector
DVec3 quatRotate(const Quat& q, DVec3 v);
DVec3 quatUnrotate(const Quat& q, DVec3 v);       // the inverse turn
double quatYaw(const Quat& q);                     // the turn about +y of where +z points, radians (0 = +z)

// ---- The world around a vessel -------------------------------------------------------------------------------------
class VesselEnv {
 public:
  virtual ~VesselEnv() = default;
  // Once a frame, for the vessel's middle: the swell's strength there (Waves::waveScale; 0 where there's no open
  // water) and the current (metres per second).
  virtual void water(double x, double z, float& swell, DVec3& current) const = 0;
  // The water's surface (metres above sea level) at (x, z) and world time t, for that swell strength.
  virtual double surface(double x, double z, double t, float swell) const = 0;
  // The top of whatever is solid under (x, z), at or below `nearY` + 0.5 m: the ground, or something built on it.
  virtual double ground(double x, double z, double nearY) const = 0;
  // Is something built (not the vessel itself) in the way at this point? For running into docks and walls.
  virtual bool blocked(DVec3 p) const = 0;
  virtual DVec3 wind(double t) const = 0;  // metres per second, level
};

// Someone or something aboard that isn't part of the hull: their weight presses where they stand.
struct VesselLoad {
  DVec3 pos;  // world metres
  double kg = 0;
};

// Something carried in the vessel's lattice that isn't a part (a station): its weight, and the space it fills.
struct VesselExtra {
  TickBox box;  // the vessel's ticks
  double kg = 0;
};

// What the one at the helm asks for.
struct Helm {
  float rudder = 0;     // -1 hard to port (turn left) .. 1 hard to starboard (turn right)
  float row = 0;        // -1 backing water .. 1 pulling
  bool sails = false;   // set (or furled)
};

struct VesselStats {
  double massKg = 0;
  double displacementKg = 0;  // what it could float, dry, before going under
  int oars = 0, sails = 0, rudders = 0, anchors = 0;
  double sailArea = 0;        // square metres
};

class Vessel {
 public:
  static constexpr double kWaterDensity = 1000, kAirDensity = 1.2, kGravity = 9.81;
  static constexpr double kRowForce = 800;        // newtons: one person rowing hard (a little more than real)
  static constexpr double kRudderTurn = 0.6;      // radians: the blade's angle at full tiller
  static constexpr double kOarReach = 1.6;        // metres: an oarlock this high over the water still reaches it
  static constexpr double kCellWidthM = kStudM, kCellHeightM = kPlateM;

  explicit Vessel(const PartLibrary& lib);
  Vessel(const Vessel&) = delete;
  Vessel& operator=(const Vessel&) = delete;

  std::uint32_t id = 0;
  Scene& scene() { return scene_; }
  const Scene& scene() const { return scene_; }

  // Where the lattice's origin is (world metres) and how it's turned; how fast the centre of mass moves (m/s) and
  // the spin (radians per second, world axes).
  DVec3 pos;
  Quat rot;
  DVec3 vel, spin;
  Helm helm;
  // A dropped anchor lies at anchorAt (world metres); the line runs from the anchor part to it.
  bool anchored = false;
  DVec3 anchorAt;

  // Stations and the like carried aboard; call rebuild() after.
  void setExtras(std::vector<VesselExtra> extras) { extras_ = std::move(extras); }
  // Works the hull out again from its parts and extras: call after anything aboard changes.
  void rebuild();
  // Moves it on by dt seconds at world time t.
  void step(float dt, double t, const VesselEnv& env, std::span<const VesselLoad> loads = {});

  // ---- Frames ----
  DVec3 toWorld(DVec3 localM) const;
  DVec3 toLocal(DVec3 worldM) const;
  DVec3 dirToWorld(DVec3 d) const;
  DVec3 dirToLocal(DVec3 d) const;
  DVec3 ticksToWorld(DVec3 ticks) const { return toWorld({ticks.x * kTickM, ticks.y * kTickM, ticks.z * kTickM}); }
  DVec3 worldToTicks(DVec3 worldM) const;
  // How fast a point fixed to the vessel moves (world metres in, m/s out).
  DVec3 velocityAt(DVec3 worldM) const;

  // ---- What it's like ----
  const VesselStats& stats() const { return stats_; }
  TickBox bounds() const { return bounds_; }           // its parts and extras, in its own ticks
  DVec3 centreOfMass() const { return com_; }          // its own metres
  DVec3 middle() const;                                 // world metres: the middle of its bounds
  double radius() const { return radius_; }            // metres from middle() to the furthest corner
  DVec3 forwardLocal() const { return forward_; }      // the bow's way in its own frame (from the rudder)
  DVec3 forward() const { return dirToWorld(forward_); }
  double heading() const;                               // radians, as Walker::yaw: 0 is +z
  double speed() const;                                 // along forward(), m/s (negative going astern)
  float flooded() const;                                // 0 dry .. 1 the insides full of water
  bool aground() const { return aground_; }
  bool capsized() const;                                // lying on its side or upside down
  double submergedShare() const { return submerged_; }  // 0 out of the water .. 1 under it
  // Sets it upright again (keeping its heading), still: after a capsize.
  void right();
  // The anchor part's line, world metres (where it leaves the boat), if it has one.
  bool hawse(DVec3& out, double* ropeM = nullptr) const;
  // The tops of its insides, column by column (its own ticks; each box is flat, min.y == max.y): where its parts wall
  // in a space, whatever stands in it. The renderer keeps the sea's surface out of them.
  const std::vector<TickBox>& insideTops() const { return lids_; }
  // Goes up by one each time rebuild() works it out again.
  std::uint32_t revision() const { return revision_; }
  // How full each of its enclosed spaces is (0..1), for saving; setting it back needs the same hull.
  const std::vector<float>& fill() const { return fill_; }
  void setFill(std::span<const float> f) {
    if (f.size() == fill_.size()) fill_.assign(f.begin(), f.end());
  }

 private:
  struct HullCell {
    double y = 0;           // local metres, the cell's middle
    float solidVol = 0;     // cubic metres of parts in it
    float airVol = 0;       // cubic metres of enclosed space in it that water may fill
    int air = -1;           // index into fill_, or -1
  };
  struct Column {
    double x = 0, z = 0;    // local metres, the column's middle
    int gi = 0, gk = 0;     // grid column
    int first = 0, count = 0;  // cells_[first .. first + count), lowest first
    double bottom = 0;      // local metres: the underside of its lowest solid cell (for resting on the ground)
    bool hasBottom = false;
  };
  struct Face {
    DVec3 c;                // local metres, the face's middle
    DVec3 n;                // local unit normal, out of the hull
    float area = 0;         // square metres
    int col = 0;            // the grid column it's in (into gridSurface_)
  };
  struct Oar {
    DVec3 pivot, blade;     // local metres
    double side = 0;        // +1 to port (left of the bow), -1 to starboard
  };
  struct Sail {
    DVec3 centre;           // local metres
    double area = 0;
  };

  int gridIndex(int i, int j, int k) const { return (j * nz_ + k) * nx_ + i; }
  void flood(double dt);
  void substep(double h, std::span<const VesselLoad> loads, DVec3 current, DVec3 wind);
  void collide(const VesselEnv& env);

  Scene scene_;
  std::vector<VesselExtra> extras_;
  VesselStats stats_;
  TickBox bounds_{};
  DVec3 com_;               // local metres
  double invMass_ = 0;
  double inertia_[3][3] = {};   // local, about the centre of mass
  double invInertia_[3][3] = {};
  double radius_ = 0;
  DVec3 forward_{0, 0, 1};
  // The rudder's blade: its top and bottom edge's middles (local metres), its plane's normal when straight (local),
  // and its area.
  bool hasRudder_ = false;
  DVec3 rudderTop_, rudderBottom_, rudderSide_;
  double rudderArea_ = 0;
  std::vector<Oar> oars_;
  std::vector<Sail> sails_;
  bool hasAnchor_ = false;
  DVec3 anchorHawse_;
  double anchorRope_ = 0;

  // The hull, by column (rebuild()).
  std::vector<Column> cols_;
  std::vector<HullCell> cells_;
  std::vector<Face> faces_;
  std::vector<float> fill_, fillTarget_;
  std::vector<TickBox> lids_;
  std::uint32_t revision_ = 0;
  double totalAir_ = 0;
  // A grid over its bounds, a cell wider each way, for flooding: 0 open water or air, 1 solid, 2 enclosed.
  int nx_ = 0, ny_ = 0, nz_ = 0;
  IVec3 gridMin_;           // the grid's (0,0,0) cell in the lattice's cells
  std::vector<std::uint8_t> kind_;
  std::vector<int> airOf_;  // grid cell -> index into fill_, or -1
  double floodClock_ = 1e9;

  // Per frame: the water's surface over each grid column, and the ground under each hull column.
  std::vector<double> gridSurface_;
  std::vector<double> colGround_;
  std::vector<DVec3> colNormal_;  // the ground's slope there: straight up where it's flat, sideways against a bank
  bool aground_ = false;
  double submerged_ = 0;
  double groundStiffness_ = 0, groundDamping_ = 0;
};

}  // namespace pb::survival
