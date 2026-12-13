// What parts stand on. The scene asks the ground three things: is a box inside it, where are its studs, and where does
// a ray hit it. The editor's build plate is a FlatGround (solid below y = 0, a stud at every stud centre on top); a
// survival world's terrain implements the same interface (pb_world), so placing parts works the same everywhere.
#pragma once

#include <functional>

#include "core/Lattice.hpp"
#include "core/parts/PartLibrary.hpp"

namespace pb {

class Ground {
 public:
  virtual ~Ground() = default;
  // True if any of the box (ticks, max exclusive) is solid ground.
  virtual bool intersects(const TickBox& box) const = 0;
  // True if a ground stud stands with the centre of its base exactly at `pos`, facing up.
  virtual bool studAt(IVec3 pos) const = 0;
  // Calls `f` with the base centre of every ground stud whose keep-out could reach into `box`.
  virtual void studsNear(const TickBox& box, const std::function<void(IVec3)>& f) const = 0;
  // Nearest hit along the ray within `maxT` (in ray-direction units): its distance and the face it went in through.
  virtual bool raycast(DVec3 origin, DVec3 dir, double maxT, double& t, Dir& face) const = 0;
};

// An endless studded plate: solid below y = 0, studs at every stud centre on y = 0.
class FlatGround : public Ground {
 public:
  bool intersects(const TickBox& box) const override { return box.min.y < 0; }
  bool studAt(IVec3 pos) const override {
    return pos.y == 0 && floorMod(pos.x, kTicksPerStud) == kTicksPerStud / 2 &&
           floorMod(pos.z, kTicksPerStud) == kTicksPerStud / 2;
  }
  void studsNear(const TickBox& box, const std::function<void(IVec3)>& f) const override {
    if (box.min.y > 2 || box.max.y < 0) return;
    for (std::int64_t sx = floorDiv(box.min.x - 10, kTicksPerStud); sx * kTicksPerStud < box.max.x + 10; ++sx)
      for (std::int64_t sz = floorDiv(box.min.z - 10, kTicksPerStud); sz * kTicksPerStud < box.max.z + 10; ++sz)
        f({sx * kTicksPerStud + kTicksPerStud / 2, 0, sz * kTicksPerStud + kTicksPerStud / 2});
  }
  bool raycast(DVec3 o, DVec3 d, double maxT, double& t, Dir& face) const override {
    if (d.y >= 0 || o.y <= 0) return false;
    t = -o.y / d.y;
    face = Dir::PosY;
    return t <= maxT;
  }
};

}  // namespace pb
