#include "editor/Placer.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pb {

namespace {

double dist2(DVec3 a, IVec3 b) {
  const double dx = a.x - double(b.x), dy = a.y - double(b.y), dz = a.z - double(b.z);
  return dx * dx + dy * dy + dz * dz;
}

struct Target {
  IVec3 pos;
  Dir dir;
  ConnTypeIndex type;
  double score;
};

}  // namespace

void HeldGroup::turn(Orientation o) {
  for (PartInstance& p : parts) {
    p.pos = o.apply(p.pos);
    p.rot = o * p.rot;
  }
}

TickBox HeldGroup::bounds(const PartLibrary& lib) const {
  TickBox out{};
  bool first = true;
  for (const PartInstance& p : parts) {
    const TickBox b = place(lib.part(p.def).bounds, p.rot, p.pos);
    if (first) {
      out = b;
      first = false;
      continue;
    }
    out.min = {std::min(out.min.x, b.min.x), std::min(out.min.y, b.min.y), std::min(out.min.z, b.min.z)};
    out.max = {std::max(out.max.x, b.max.x), std::max(out.max.y, b.max.y), std::max(out.max.z, b.max.z)};
  }
  return out;
}

void HeldGroup::normalize(const PartLibrary& lib) {
  if (parts.empty()) return;
  const IVec3 shift = bounds(lib).min;
  for (PartInstance& p : parts) p.pos = p.pos - shift;
}

std::vector<GroupConnector> HeldGroup::connectors(const PartLibrary& lib) const {
  std::vector<GroupConnector> out;
  for (std::uint32_t i = 0; i < parts.size(); ++i) {
    const PartInstance& p = parts[i];
    const PartDef& d = lib.part(p.def);
    for (std::uint16_t c = 0; c < d.connectors.size(); ++c) {
      const ConnectorDef& cd = d.connectors[c];
      out.push_back({i, c, cd.type, p.rot.apply(cd.pos) + p.pos, rotate(p.rot, cd.dir)});
    }
  }
  return out;
}

std::vector<PartInstance> placedParts(const HeldGroup& group, IVec3 offset) {
  std::vector<PartInstance> out = group.parts;
  for (PartInstance& p : out) p.pos = p.pos + offset;
  return out;
}

bool checkGroup(const Scene& scene, const HeldGroup& group, IVec3 offset, const PlacerOptions& opt,
                std::string* reason) {
  bool connected = false;
  PlacementOptions po;
  po.requireConnection = false;
  po.ignore = opt.ignore;
  for (const PartInstance& p : group.parts) {
    const PlacementResult r = scene.evaluate({p.def, p.frame, p.pos + offset, p.rot}, po);
    if (!r.valid) {
      if (reason) *reason = r.reason;
      return false;
    }
    connected = connected || !r.connections.empty();
  }
  if (opt.requireConnection && !connected) {
    if (reason) *reason = "not connected to anything";
    return false;
  }
  return true;
}

PlacementTry findPlacement(const Scene& scene, const HeldGroup& group, const RayHit& hit, const PlacerOptions& opt) {
  PlacementTry out;
  if (group.empty()) return out;
  const PartLibrary& lib = scene.library();
  const std::vector<GroupConnector> conns = group.connectors(lib);
  if (conns.empty()) return out;

  // The leads for each direction, the ones nearest the middle of the group's footprint first.
  const TickBox gb = group.bounds(lib);
  const DVec3 mid{(gb.min.x + gb.max.x) * 0.5, (gb.min.y + gb.max.y) * 0.5, (gb.min.z + gb.max.z) * 0.5};
  std::vector<int> leads[6];
  for (int i = 0; i < int(conns.size()); ++i) leads[int(conns[i].dir)].push_back(i);
  // Leads on the group's outer face in their direction come first (a stacked group's bottom studs, not the ones
  // hidden between its parts), then the ones nearest the middle of that face.
  for (int d = 0; d < 6; ++d) {
    const IVec3 n = dirVector(Dir(d));
    std::stable_sort(leads[d].begin(), leads[d].end(), [&](int a, int b) {
      auto key = [&](const GroupConnector& c) {
        const double out = double(c.pos.x * n.x + c.pos.y * n.y + c.pos.z * n.z);
        const double dx = n.x ? 0.0 : c.pos.x - mid.x, dy = n.y ? 0.0 : c.pos.y - mid.y,
                     dz = n.z ? 0.0 : c.pos.z - mid.z;
        return std::pair(-out, dx * dx + dy * dy + dz * dz);
      };
      return key(conns[a]) < key(conns[b]);
    });
  }
  auto leadFor = [&](Dir d) -> const GroupConnector* {
    const auto& l = leads[int(d)];
    if (l.empty()) return nullptr;
    const int n = int(l.size());
    return &conns[l[((opt.leadCycle % n) + n) % n]];
  };

  // Candidate targets: free connectors of parts near the point, and ground studs.
  std::vector<Target> targets;
  const double reach = 3.0 * kTicksPerStud;
  auto near = [&](const TickBox& b) {
    return hit.point.x > b.min.x - reach && hit.point.x < b.max.x + reach && hit.point.y > b.min.y - reach &&
           hit.point.y < b.max.y + reach && hit.point.z > b.min.z - reach && hit.point.z < b.max.z + reach;
  };
  auto ignored = [&](PartId id) { return std::find(opt.ignore.begin(), opt.ignore.end(), id) != opt.ignore.end(); };
  auto score = [&](IVec3 pos, Dir dir) {
    double s = dist2(hit.point, pos);
    // Pointing at a face prefers the connectors on that face.
    if (dir != hit.face) s += 12.0 * 12.0;
    return s;
  };
  std::vector<WorldConnector> wc;
  for (const PartInstance& p : scene.parts()) {
    if (ignored(p.id) || !near(scene.worldBounds(p))) continue;
    wc.clear();
    scene.worldConnectors(p, wc);
    for (std::uint16_t c = 0; c < wc.size(); ++c) {
      if (scene.connectorUsed(p.id, c)) continue;
      // A connector stays free while its mate is being moved; worth offering either way (evaluate decides).
      targets.push_back({wc[c].pos, wc[c].dir, wc[c].type, score(wc[c].pos, wc[c].dir)});
    }
  }
  const ConnTypeIndex stud = lib.findConnectorType("pb:stud");
  if (scene.groundEnabled && stud != kNone16) {
    // Ground studs within two studs of the point under the mouse (on flat ground or terrain alike).
    const IVec3 c{std::llround(hit.point.x), std::llround(hit.point.y), std::llround(hit.point.z)};
    const TickBox around{{c.x - 2 * kTicksPerStud, c.y - 3 * kTicksPerPlate, c.z - 2 * kTicksPerStud},
                         {c.x + 2 * kTicksPerStud, c.y + 3 * kTicksPerPlate, c.z + 2 * kTicksPerStud}};
    scene.ground().studsNear(around, [&](IVec3 pos) {
      if (std::llabs(pos.x - c.x) > 2 * kTicksPerStud + 5 || std::llabs(pos.z - c.z) > 2 * kTicksPerStud + 5) return;
      double s = dist2(hit.point, pos);
      if (hit.part != kGround) s += 12.0 * 12.0;  // pointing at a part: its studs first
      targets.push_back({pos, Dir::PosY, stud, s});
    });
  }
  std::sort(targets.begin(), targets.end(), [](const Target& a, const Target& b) { return a.score < b.score; });

  // The group footprint should land under the mouse, not just the lead: aim the lead at the target, then try.
  std::vector<IVec3> tried;
  int tries = 0;
  for (const Target& t : targets) {
    if (tries >= opt.maxCandidates) break;
    const GroupConnector* lead = leadFor(opposite(t.dir));
    if (!lead || !lib.rule(lead->type, t.type)) continue;
    const IVec3 offset = t.pos - lead->pos;
    if (std::find(tried.begin(), tried.end(), offset) != tried.end()) continue;
    tried.push_back(offset);
    ++tries;
    std::string reason;
    const bool ok = checkGroup(scene, group, offset, opt, &reason);
    if (!out.found || ok) {
      out.found = true;
      out.offset = offset;
      out.valid = ok;
      out.reason = ok ? std::string() : reason;
      out.leadsForDir = int(leads[int(lead->dir)].size());
    }
    if (ok) break;
  }
  return out;
}

}  // namespace pb
