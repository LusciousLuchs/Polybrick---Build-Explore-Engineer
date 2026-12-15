// The construction model: placed parts, the connections between them, and the indexes that make placement checks,
// connection detection and picking fast. See docs/ARCHITECTURE.md, section 3.
//
// Phase 1 scope: one lattice frame (the world frame). Parts already record their frame, so hinged and moving frames
// (Phases 2 and 3) add to this model rather than change it. Assemblies are the connected groups of parts and are
// derived from the connection graph (assemblyOf), not stored.
//
// Edits go through commands (core/command), which call the low-level add/remove/set functions here.
#pragma once

#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/Lattice.hpp"
#include "core/assembly/Ground.hpp"
#include "core/parts/PartLibrary.hpp"

namespace pb {

using PartId = std::uint32_t;   // stable, never reused; 0 means "none" or the ground
using FrameId = std::uint16_t;
inline constexpr PartId kGround = 0;

struct PartInstance {
  PartId id = 0;
  PartIndex def = kNoPart;
  FrameId frame = 0;
  IVec3 pos;              // ticks: where the part's local origin goes
  Orientation rot;
  ColorIndex color = 0;
  MaterialIndex material = 0;
  std::uint8_t flags = 0;
  bool operator==(const PartInstance&) const = default;
};

// A connection between connector `connA` of part `a` and connector `connB` of part `b`.
// b == kGround means the ground's stud grid (connB is unused).
struct Connection {
  PartId a = 0;
  std::uint16_t connA = 0;
  PartId b = 0;
  std::uint16_t connB = 0;
  JointKind kind = JointKind::Rigid;
};

struct Placement {
  PartIndex def = kNoPart;
  FrameId frame = 0;
  IVec3 pos;
  Orientation rot;
};

struct PlacementResult {
  bool valid = false;
  std::vector<Connection> connections;  // a = the new part (id 0 until placed)
  std::vector<PartId> blockers;         // parts it would intersect (kGround for the ground)
  std::string reason;                   // why it is invalid, for the UI
};

struct PlacementOptions {
  bool requireConnection = true;        // a part must connect to something (no floating parts)
  std::span<const PartId> ignore = {};  // parts treated as absent (for moving a selection)
};

// A connector in world (frame) coordinates.
struct WorldConnector {
  ConnTypeIndex type;
  IVec3 pos;
  Dir dir;
};

enum class EventType : std::uint8_t { PartAdded, PartRemoved, PartChanged };
struct Event {
  EventType type;
  PartId part;
};

struct RayHit {
  PartId part = 0;       // kGround if the ground was hit
  double t = 0;          // distance along the ray, in ray-direction units
  DVec3 point;           // ticks
  Dir face = Dir::PosY;  // the face that was hit, as its outward direction
};

class Scene {
 public:
  explicit Scene(const PartLibrary& lib);

  const PartLibrary& library() const { return *lib_; }

  // ---- Queries ----
  PlacementResult evaluate(const Placement& p, const PlacementOptions& opt = {}) const;
  const PartInstance* find(PartId id) const;
  const std::vector<PartInstance>& parts() const { return parts_; }
  std::size_t partCount() const { return parts_.size(); }
  std::size_t connectionCount() const { return connectionCount_; }
  const std::vector<Connection>& connectionsOf(PartId id) const;
  bool connectorUsed(PartId id, std::uint16_t conn) const;
  // Every part joined to `id` through connections (not through the ground), including `id` itself.
  std::vector<PartId> assemblyOf(PartId id) const;

  TickBox worldBounds(const PartInstance& p) const;
  void worldConnectors(const PartInstance& p, std::vector<WorldConnector>& out) const;
  WorldConnector worldConnector(const PartInstance& p, std::uint16_t conn) const;

  // Does any part's solid body overlap `box` (ticks)? `top`, if given, gets the highest top among them.
  bool solidIn(const TickBox& box, std::int64_t* top = nullptr) const;

  // Nearest part face or ground hit along a ray (origin and direction in ticks), no further than maxT (in the units of
  // `dir`: ticks for a unit direction). Ignores parts in `ignore`. Give a maxT whenever the ground is big: a ray that
  // misses a survival world's terrain otherwise walks a long way through it.
  bool raycast(DVec3 origin, DVec3 dir, RayHit& hit, std::span<const PartId> ignore = {},
               double maxT = std::numeric_limits<double>::infinity()) const;

  // Stable fingerprint of the construction: the same parts and connections give the same hash, whatever order they
  // were added in. The id counter is not included, so undoing everything gets back the starting hash.
  std::uint64_t stateHash() const;

  // ---- Low-level edits (commands use these) ----
  PartId allocateId() { return nextId_++; }
  PartId nextId() const { return nextId_; }
  void setNextId(PartId id) { nextId_ = id; }
  // Adds a part (its id must be non-zero and unused) and the connections evaluate() finds. Returns false, changing
  // nothing, if the placement is invalid under `opt`.
  bool addPart(const PartInstance& p, const PlacementOptions& opt, std::string* reason = nullptr);
  bool removePart(PartId id, PartInstance* removed = nullptr);
  bool setColor(PartId id, ColorIndex c);
  void clear();

  std::vector<Event> takeEvents();
  // Lets a command that fails part-way withdraw the events of the edits it rolled back.
  std::size_t eventMark() const { return events_.size(); }
  void dropEventsSince(std::size_t mark) { if (mark < events_.size()) events_.resize(mark); }

  // Rules
  bool groundEnabled = true;  // parts stand on (and plug into) the ground
  // The ground: a flat studded plate at y = 0 unless set (a survival world sets its terrain). Not owned.
  void setGround(const Ground* g) { ground_ = g ? g : &flat_; }
  const Ground& ground() const { return *ground_; }

 private:
  struct BoxEntry {
    PartId part;
    TickBox box;
    std::uint16_t conn;  // kNone16 for a solid box; else the stud whose keep-out volume this is
  };
  struct ConnKey {
    std::int64_t x, y, z;
    Dir dir;
    bool operator==(const ConnKey&) const = default;
  };
  struct ConnKeyHash {
    std::size_t operator()(const ConnKey& k) const;
  };
  struct ConnRef {
    PartId part;
    std::uint16_t conn;
  };

  void index(const PartInstance& p);
  void unindex(const PartInstance& p);
  void boxesOf(const PartInstance& p, std::vector<BoxEntry>& out) const;
  template <class F> void forCells(const TickBox& b, F&& f) const;

  const PartLibrary* lib_;
  ConnTypeIndex studType_ = kNone16;
  std::vector<PartInstance> parts_;
  std::unordered_map<PartId, std::uint32_t> slot_;
  std::unordered_map<PartId, std::vector<Connection>> links_;  // both ends of each connection
  std::size_t connectionCount_ = 0;
  std::unordered_map<ConnKey, std::vector<ConnRef>, ConnKeyHash> connectors_;
  std::unordered_map<std::uint64_t, std::vector<BoxEntry>> cells_;
  std::vector<Event> events_;
  PartId nextId_ = 1;
  FlatGround flat_;
  const Ground* ground_ = &flat_;
};

}  // namespace pb
