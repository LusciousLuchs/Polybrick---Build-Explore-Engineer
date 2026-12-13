// Snapping a held group of parts to the construction under the mouse.
//
// The group has a "lead" connector (Tab picks another). Placing means mating the lead with a free connector of the
// scene, or with a ground stud: the group moves so the two connectors meet. The nearest few candidates to the point
// under the mouse are tried in order, and the first spot where every part fits and the group connects to something
// wins. This is pure construction logic (no rendering), so it is unit-tested.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "core/assembly/Scene.hpp"

namespace pb {

struct GroupConnector {
  std::uint32_t part;      // index into HeldGroup::parts
  std::uint16_t conn;      // connector index in that part's definition
  ConnTypeIndex type;
  IVec3 pos;               // group coordinates
  Dir dir;
};

// Parts held by the mouse, in group coordinates (the group origin is arbitrary; snapping moves it).
struct HeldGroup {
  std::vector<PartInstance> parts;

  bool empty() const { return parts.empty(); }
  // Turns the whole group about its origin.
  void turn(Orientation o);
  // Moves the parts so their bounding box starts at the origin on X and Z and sits on y = 0.
  void normalize(const PartLibrary& lib);
  std::vector<GroupConnector> connectors(const PartLibrary& lib) const;
  TickBox bounds(const PartLibrary& lib) const;
};

struct PlacementTry {
  bool found = false;      // a candidate spot exists (it may still be blocked)
  bool valid = false;      // the group fits and connects there
  IVec3 offset;            // add to every part's position
  std::string reason;      // why the best spot is blocked
  int leadsForDir = 0;     // how many lead connectors face the way the chosen one does (for "Tab: n")
};

struct PlacerOptions {
  int leadCycle = 0;                   // Tab presses: picks among the leads facing the same way
  bool requireConnection = true;
  std::span<const PartId> ignore = {}; // parts being moved
  int maxCandidates = 16;
};

PlacementTry findPlacement(const Scene& scene, const HeldGroup& group, const RayHit& hit, const PlacerOptions& opt);

// Checks the group at `offset`: every part fits, and (with requireConnection) the group connects to something.
bool checkGroup(const Scene& scene, const HeldGroup& group, IVec3 offset, const PlacerOptions& opt,
                std::string* reason);

// The parts of the group moved by `offset`, keeping their ids.
std::vector<PartInstance> placedParts(const HeldGroup& group, IVec3 offset);

}  // namespace pb
