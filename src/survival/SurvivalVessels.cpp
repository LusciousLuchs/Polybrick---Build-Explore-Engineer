// Vessels in the survival world: launching a hull you built at the water's edge, the helm, the anchor, building and
// workstations aboard, and moving them on each tick. survival/Vessel.cpp does the floating; this is the world around
// it.
#include <algorithm>
#include <cmath>

#include "survival/SurvivalWorld.hpp"
#include "world/Noise.hpp"

namespace pb::survival {

using world::CellPos;
using world::kCellM;

namespace {

DVec3 add(DVec3 a, DVec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
DVec3 sub(DVec3 a, DVec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
DVec3 mul(DVec3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double dot(DVec3 a, DVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double len(DVec3 a) { return std::sqrt(dot(a, a)); }
double dist(DVec3 a, DVec3 b) { return len(sub(a, b)); }
bool overlaps(const TickBox& a, const TickBox& b) {
  return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z &&
         b.min.z < a.max.z;
}

constexpr double kStationKgPerM3 = 150;    // a workstation's weight for its size (a stove or a furnace weighs more)
constexpr double kHeavyStationKgPerM3 = 450;
constexpr std::uint64_t kWindSalt = 0x57A1D;

// A part-local point (ticks, possibly fractional) in its lattice's ticks.
DVec3 partPoint(const PartInstance& p, DVec3 v) {
  const IVec3 ax = p.rot.apply({1, 0, 0}), ay = p.rot.apply({0, 1, 0}), az = p.rot.apply({0, 0, 1});
  return {p.pos.x + ax.x * v.x + ay.x * v.y + az.x * v.z, p.pos.y + ax.y * v.x + ay.y * v.y + az.y * v.z,
          p.pos.z + ax.z * v.x + ay.z * v.y + az.z * v.z};
}

DVec3 middleTicks(const TickBox& b) {
  return {(b.min.x + b.max.x) * 0.5, (b.min.y + b.max.y) * 0.5, (b.min.z + b.max.z) * 0.5};
}

DVec3 metres(DVec3 ticks) { return {ticks.x * kTickM, ticks.y * kTickM, ticks.z * kTickM}; }

// Smooth noise in one dimension, -1..1.
double smooth1(std::uint64_t seed, std::uint64_t salt, double x) {
  const double f = std::floor(x);
  const std::int64_t i = std::int64_t(f);
  const double a = noise::unit(noise::hash(seed, salt, i, 0)) * 2 - 1, b = noise::unit(noise::hash(seed, salt, i + 1, 0)) * 2 - 1;
  return a + (b - a) * noise::fade(x - f);
}

TickBox growBox(const TickBox& a, const TickBox& b) {
  return {{std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z)},
          {std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z)}};
}

// The rudder a vessel steers by: the first upright one, as Vessel::rebuild picks it.
const PartInstance* rudderOf(const Vessel& v) {
  const PartLibrary& lib = v.scene().library();
  for (const PartInstance& p : v.scene().parts())
    if (lib.part(p.def).function.kind == "rudder" && p.rot.upright()) return &p;
  return nullptr;
}

}  // namespace

// ---- The world as a vessel sees it ------------------------------------------------------------------------------------

void SurvivalWorld::VesselWorld::water(double x, double z, float& swell, DVec3& current) const {
  const world::WaterPoint p = world::waterPoint(w_.terrain_, x, z);
  swell = p.water ? p.scale : 0.0f;
  current = {p.flowX, 0, p.flowZ};
}

double SurvivalWorld::VesselWorld::surface(double x, double z, double t, float swell) const {
  return swell > 0 ? w_.waves_.height(x, z, t, swell) : 0.0;
}

double SurvivalWorld::VesselWorld::ground(double x, double z, double nearY) const {
  const std::int64_t cx = std::int64_t(std::floor(x / kCellM)), cz = std::int64_t(std::floor(z / kCellM));
  const double limit = nearY + 0.5;
  double g = double(w_.terrain_.surfaceY(cx, cz)) * kPlateM;
  if (g > limit) {
    // An overhang (or a bridge of earth) over it: the highest solid cell under the limit.
    std::int64_t y = std::int64_t(std::floor(limit / kPlateM));
    const std::int64_t stop = y - 200;
    while (y > stop && !w_.terrain_.solid(cx, y - 1, cz)) --y;
    g = y > stop ? double(y) * kPlateM : -1e3;
  }
  // Something built: a pier's deck, a slipway.
  const std::int64_t tx = std::int64_t(std::floor(x / kTickM)), tz = std::int64_t(std::floor(z / kTickM));
  const std::int64_t yTop = std::int64_t(std::floor(limit / kTickM));
  const std::int64_t yBot = std::max(std::int64_t(std::floor(g / kTickM)), yTop - 400);
  if (yBot < yTop) {
    std::int64_t top = 0;
    if (w_.scene_.solidIn({{tx, yBot, tz}, {tx + 1, yTop, tz + 1}}, &top)) g = std::max(g, double(top) * kTickM);
  }
  return g;
}

bool SurvivalWorld::VesselWorld::blocked(DVec3 p) const {
  const IVec3 t{std::int64_t(std::floor(p.x / kTickM)), std::int64_t(std::floor(p.y / kTickM)), std::int64_t(std::floor(p.z / kTickM))};
  const TickBox box{t, {t.x + 1, t.y + 1, t.z + 1}};
  return w_.scene_.solidIn(box) || w_.boxHitsStation(box);
}

DVec3 SurvivalWorld::windAt(double t) const {
  // The prevailing wind swings up to about 35 degrees either way over an hour or so, blows harder when the sea is
  // rough, and gusts.
  const std::uint64_t seed = gen_.settings().seed;
  const double swing = 0.61 * smooth1(seed, kWindSalt, t / 2400.0);
  const double gust = 1.0 + 0.2 * smooth1(seed, kWindSalt + 1, t / 9.0) + 0.1 * smooth1(seed, kWindSalt + 2, t / 2.7);
  const double speed = (3.0 + 5.0 * waves_.seaState(t)) * gust;
  const double c = std::cos(swing), s = std::sin(swing);
  const double wx = waves_.windX(), wz = waves_.windZ();
  return {(wx * c - wz * s) * speed, 0, (wx * s + wz * c) * speed};
}

// ---- Finding them -----------------------------------------------------------------------------------------------------

Vessel* SurvivalWorld::vessel(std::uint32_t id) {
  for (auto& v : vessels_)
    if (v->id == id) return v.get();
  return nullptr;
}

const Vessel* SurvivalWorld::vessel(std::uint32_t id) const {
  for (const auto& v : vessels_)
    if (v->id == id) return v.get();
  return nullptr;
}

void SurvivalWorld::refreshVessel(Vessel& v) {
  std::vector<VesselExtra> extras;
  for (const Station& s : stations_) {
    if (s.vessel != v.id) continue;
    const TickBox t = stationTicks(s);
    const IVec3 sz = t.size();
    const double m3 = double(sz.x) * double(sz.y) * double(sz.z) * kTickM * kTickM * kTickM;
    extras.push_back({t, m3 * (rules_.station(s.def).fuel ? kHeavyStationKgPerM3 : kStationKgPerM3)});
  }
  v.setExtras(std::move(extras));
  v.rebuild();
}

bool SurvivalWorld::boxHitsStationOn(std::uint32_t vid, const TickBox& t, std::uint32_t except) const {
  for (const Station& s : stations_)
    if (s.vessel == vid && s.id != except && overlaps(stationTicks(s), t)) return true;
  return false;
}

// ---- Launching --------------------------------------------------------------------------------------------------------

Result SurvivalWorld::canLaunch(PartId rudder) const {
  if (player_.dead) return Result::no("");
  const PartInstance* r = scene_.find(rudder);
  if (!r) return Result::no("Nothing there");
  if (rules_.parts().part(r->def).function.kind != "rudder") return Result::no("Launch a boat from its rudder");
  if (!r->rot.upright()) return Result::no("The rudder must hang upright");
  if (!inReach(metres(middleTicks(scene_.worldBounds(*r))))) return Result::no("Too far away");
  const std::vector<PartId> ids = scene_.assemblyOf(rudder);
  if (ids.size() < 2) return Result::no("Fix the rudder to the stern of a hull first");
  if (int(ids.size()) > kMaxVesselParts) return Result::no("Too many parts to float as one boat");
  TickBox b = scene_.worldBounds(*r);
  for (PartId id : ids) b = growBox(b, scene_.worldBounds(*scene_.find(id)));
  const IVec3 sz = b.size();
  if (double(std::max({sz.x, sz.y, sz.z})) * kTickM > kMaxVesselM) return Result::no("Too big to float as one boat");
  // It has to reach the water: its keel no higher than a little over the sea, and open water under or beside it.
  if (double(b.min.y) * kTickM > 0.6) return Result::no("It's too high up: build it at the water's edge");
  const std::int64_t x0 = floorDiv(b.min.x, kTicksPerStud) - 1, x1 = floorDiv(b.max.x - 1, kTicksPerStud) + 1;
  const std::int64_t z0 = floorDiv(b.min.z, kTicksPerStud) - 1, z1 = floorDiv(b.max.z - 1, kTicksPerStud) + 1;
  const std::int64_t step = std::max<std::int64_t>(1, std::max(x1 - x0, z1 - z0) / 48);
  bool water = false, ice = false;
  for (std::int64_t x = x0; x <= x1 && !water; x += step)
    for (std::int64_t z = z0; z <= z1 && !water; z += step) {
      if (terrain_.openWater(x, -1, z)) water = true;
      else if (terrain_.water(x, -1, z) && terrain_.frozenOver(x, z)) ice = true;
    }
  if (!water) return Result::no(ice ? "The water is frozen" : "It must touch the water to launch");
  return Result::yes("Launch");
}

Result SurvivalWorld::launch(PartId rudder, std::uint32_t* vesselId) {
  Result r = canLaunch(rudder);
  if (!r.ok) return r;
  const PartInstance rp = *scene_.find(rudder);
  const std::vector<PartId> ids = scene_.assemblyOf(rudder);
  // Its lattice lines up with the world's to begin with, its origin at the rudder's cell: every part keeps its place
  // and the workstations on it their cells.
  const IVec3 o{floorDiv(rp.pos.x, kTicksPerStud) * kTicksPerStud, floorDiv(rp.pos.y, kTicksPerPlate) * kTicksPerPlate,
                floorDiv(rp.pos.z, kTicksPerStud) * kTicksPerStud};
  auto v = std::make_unique<Vessel>(rules_.parts());
  v->id = nextVessel_++;
  v->pos = metres({double(o.x), double(o.y), double(o.z)});
  // Workstations standing on the hull go with it.
  std::vector<TickBox> hull;
  hull.reserve(ids.size());
  for (PartId id : ids) hull.push_back(scene_.worldBounds(*scene_.find(id)));
  for (Station& s : stations_) {
    if (s.vessel) continue;
    const TickBox t = stationTicks(s);
    const TickBox below{{t.min.x, t.min.y - 1, t.min.z}, {t.max.x, t.min.y, t.max.z}};
    for (const TickBox& h : hull)
      if (overlaps(h, below)) {
        s.vessel = v->id;
        s.cell = {s.cell.x - o.x / kTicksPerStud, s.cell.y - o.y / kTicksPerPlate, s.cell.z - o.z / kTicksPerStud};
        break;
      }
  }
  // The parts move into its lattice, keeping their ids there.
  std::vector<PartInstance> moved;
  moved.reserve(ids.size());
  for (PartId id : ids) {
    PartInstance p;
    if (scene_.removePart(id, &p)) moved.push_back(p);
  }
  scene_.takeEvents();
  PlacementOptions loose;
  loose.requireConnection = false;
  for (PartInstance p : moved) {
    p.pos = {p.pos.x - o.x, p.pos.y - o.y, p.pos.z - o.z};
    v->scene().addPart(p, loose);
  }
  v->scene().takeEvents();
  refreshVessel(*v);
  if (vesselId) *vesselId = v->id;
  const VesselStats& st = v->stats();
  vessels_.push_back(std::move(v));
  std::string what = "Launched";
  if (st.oars || st.sails) {
    what += ":";
    if (st.oars) what += " " + std::to_string(st.oars) + (st.oars == 1 ? " oar" : " oars");
    if (st.sails) what += std::string(st.oars ? "," : "") + " " + std::to_string(st.sails) + (st.sails == 1 ? " sail" : " sails");
  }
  return Result::yes(what);
}

// ---- Building aboard --------------------------------------------------------------------------------------------------

Result SurvivalWorld::canPlacePartOn(std::uint32_t vid, const PartInstance& p) const {
  if (player_.dead) return Result::no("");
  const Vessel* v = vessel(vid);
  if (!v) return Result::no("Nothing there");
  if (p.def >= rules_.parts().parts().size()) return Result::no("Unknown part");
  if (player_.inv.partCount(p.def, p.material) < 1) return Result::no("You have none of those");
  if (int(v->scene().partCount()) >= kMaxVesselParts) return Result::no("It can't take any more parts");
  Placement pl;
  pl.def = p.def;
  pl.frame = p.frame;
  pl.pos = p.pos;
  pl.rot = p.rot;
  const PlacementResult res = v->scene().evaluate(pl);
  if (!res.valid) return Result::no(res.reason.empty() ? "It doesn't fit there" : res.reason);
  PartInstance q = p;
  const TickBox b = v->scene().worldBounds(q);
  if (!inReach(v->ticksToWorld(middleTicks(b)))) return Result::no("Too far away");
  if (boxHitsStationOn(vid, b)) return Result::no("A workstation is in the way");
  // Not inside you: your box, as the vessel sees it (a little narrower, as it's turned).
  const double hw = kPlayerWidth * 0.35;
  DVec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
  for (int c = 0; c < 8; ++c) {
    const DVec3 w{player_.pos.x + ((c & 1) ? hw : -hw), player_.pos.y + ((c & 2) ? kPlayerHeight : 0.05),
                  player_.pos.z + ((c & 4) ? hw : -hw)};
    const DVec3 t = v->worldToTicks(w);
    lo = {std::min(lo.x, t.x), std::min(lo.y, t.y), std::min(lo.z, t.z)};
    hi = {std::max(hi.x, t.x), std::max(hi.y, t.y), std::max(hi.z, t.z)};
  }
  if (lo.x < b.max.x && b.min.x < hi.x && lo.y < b.max.y && b.min.y < hi.y && lo.z < b.max.z && b.min.z < hi.z)
    return Result::no("You're standing there");
  return Result::yes();
}

Result SurvivalWorld::placePartOn(std::uint32_t vid, PartInstance p) {
  Result r = canPlacePartOn(vid, p);
  if (!r.ok) return r;
  Vessel& v = *vessel(vid);
  p.id = v.scene().allocateId();
  std::string reason;
  if (!v.scene().addPart(p, {}, &reason)) return Result::no(reason);
  v.scene().takeEvents();
  player_.inv.removePart(p.def, p.material);
  refreshVessel(v);
  return Result::yes();
}

Result SurvivalWorld::dismantleFrom(std::uint32_t vid, PartId id) {
  if (player_.dead) return Result::no("");
  Vessel* v = vessel(vid);
  if (!v) return Result::no("Nothing there");
  const PartInstance* p = v->scene().find(id);
  if (!p) return Result::no("Nothing there");
  const TickBox b = v->scene().worldBounds(*p);
  if (!inReach(v->ticksToWorld(middleTicks(b)))) return Result::no("Too far away");
  // A workstation standing on it would be left in the air.
  const TickBox above{{b.min.x, b.max.y, b.min.z}, {b.max.x, b.max.y + 1, b.max.z}};
  if (boxHitsStationOn(vid, above)) return Result::no("A workstation stands on it");
  PartInstance removed;
  if (!v->scene().removePart(id, &removed)) return Result::no("Nothing there");
  v->scene().takeEvents();
  player_.inv.addPart(removed.def, removed.material);
  bool stationsAboard = false;
  for (const Station& s : stations_) stationsAboard = stationsAboard || s.vessel == vid;
  if (v->scene().partCount() == 0 && !stationsAboard) {
    if (helm_ == vid) helm_ = 0;
    vessels_.erase(std::find_if(vessels_.begin(), vessels_.end(), [&](const auto& u) { return u->id == vid; }));
  } else {
    refreshVessel(*v);
    if (helm_ == vid && !rudderOf(*v)) helm_ = 0;
  }
  return Result::yes("+ 1 " + rules_.parts().part(removed.def).name);
}

Result SurvivalWorld::canPlaceStationOn(std::uint32_t vid, int slot, CellPos cell, int rot) const {
  if (player_.dead) return Result::no("");
  const Vessel* v = vessel(vid);
  if (!v) return Result::no("Nothing there");
  if (slot < 0 || slot >= Inventory::kSlots) return Result::no("");
  const ItemStack& s = player_.inv.slots[std::size_t(slot)];
  if (s.empty() || rules_.item(s.item).placesStation == kHand) return Result::no("That isn't a workstation");
  const StationIndex def = rules_.item(s.item).placesStation;
  CellPos lo, hi;
  stationBox(def, cell, rot, lo, hi);
  const TickBox t{{lo.x * kTicksPerStud, lo.y * kTicksPerPlate, lo.z * kTicksPerStud},
                  {hi.x * kTicksPerStud, hi.y * kTicksPerPlate, hi.z * kTicksPerStud}};
  if (!inReach(v->ticksToWorld(middleTicks(t)))) return Result::no("Too far away");
  // A deck under most of it, and room for it.
  int under = 0, total = 0;
  for (std::int64_t x = lo.x; x < hi.x; ++x)
    for (std::int64_t z = lo.z; z < hi.z; ++z) {
      ++total;
      const TickBox below{{x * kTicksPerStud + 2, (lo.y - 1) * kTicksPerPlate, z * kTicksPerStud + 2},
                          {x * kTicksPerStud + 8, lo.y * kTicksPerPlate, z * kTicksPerStud + 8}};
      if (v->scene().solidIn(below)) ++under;
    }
  if (under * 3 < total * 2) return Result::no("It needs a flat deck under it");
  if (v->scene().solidIn(t)) return Result::no("A part is in the way");
  if (boxHitsStationOn(vid, t)) return Result::no("Another workstation is in the way");
  return Result::yes(rules_.station(def).name);
}

Result SurvivalWorld::placeStationOn(std::uint32_t vid, int slot, CellPos cell, int rot) {
  Result r = canPlaceStationOn(vid, slot, cell, rot);
  if (!r.ok) return r;
  ItemStack& s = player_.inv.slots[std::size_t(slot)];
  Station st;
  st.id = nextStation_++;
  st.def = rules_.item(s.item).placesStation;
  st.vessel = vid;
  st.cell = cell;
  st.rot = rot & 3;
  st.items.resize(std::size_t(rules_.station(st.def).slots));
  st.updated = time_;
  stations_.push_back(st);
  if (--s.count <= 0) s = {};
  refreshVessel(*vessel(vid));
  return Result::yes("Placed " + rules_.station(st.def).name);
}

// ---- The helm and the anchor ------------------------------------------------------------------------------------------

bool SurvivalWorld::helmSpot(std::uint32_t vid, DVec3& feet) const {
  const Vessel* v = vessel(vid);
  if (!v) return false;
  const PartInstance* r = rudderOf(*v);
  if (!r) return false;
  // Just forward of the tiller's end, on whatever is under it there.
  const PartDef& d = rules_.parts().part(r->def);
  const DVec3 a = d.function.a;
  const DVec3 spot = partPoint(*r, {a.x, a.y, double(d.bounds.max.z) + 8});
  const DVec3 mount = partPoint(*r, {a.x, a.y, a.z});
  const std::int64_t sx = std::int64_t(std::floor(spot.x)), sz = std::int64_t(std::floor(spot.z));
  const std::int64_t yTop = std::int64_t(std::floor(std::max(spot.y, mount.y))) + 12;
  std::int64_t top = 0;
  double y = mount.y;
  if (v->scene().solidIn({{sx - 3, v->bounds().min.y, sz - 3}, {sx + 3, yTop, sz + 3}}, &top)) y = double(top);
  feet = v->ticksToWorld({spot.x, y, spot.z});
  return true;
}

Result SurvivalWorld::takeHelm(std::uint32_t vid) {
  if (player_.dead) return Result::no("");
  Vessel* v = vessel(vid);
  if (!v) return Result::no("Nothing there");
  const PartInstance* r = rudderOf(*v);
  if (!r) return Result::no("It has no rudder to steer by");
  if (v->capsized()) return Result::no("It's capsized: right it first");
  DVec3 spot;
  helmSpot(vid, spot);
  if (!inReach(spot) && !inReach(v->ticksToWorld(middleTicks(v->scene().worldBounds(*r))))) return Result::no("Too far away");
  helm_ = vid;
  v->helm.rudder = 0;
  v->helm.row = 0;
  return Result::yes("You take the helm");
}

void SurvivalWorld::leaveHelm() {
  if (Vessel* v = vessel(helm_)) {
    v->helm.rudder = 0;
    v->helm.row = 0;
  }
  helm_ = 0;
}

void SurvivalWorld::steer(const Helm& h) {
  Vessel* v = vessel(helm_);
  if (!v || player_.dead) return;
  v->helm.rudder = std::clamp(h.rudder, -1.0f, 1.0f);
  v->helm.row = std::clamp(h.row, -1.0f, 1.0f);
  v->helm.sails = h.sails;
}

Result SurvivalWorld::toggleAnchor(std::uint32_t vid) {
  if (player_.dead) return Result::no("");
  Vessel* v = vessel(vid);
  DVec3 h;
  double rope = 0;
  if (!v || !v->hawse(h, &rope)) return Result::no("It has no anchor");
  if (helm_ != vid && !inReach(h)) return Result::no("Too far away");
  if (v->anchored) {
    v->anchored = false;
    return Result::yes("Anchor up");
  }
  const double g = vesselWorld_.ground(h.x, h.z, h.y - 1.0);
  if (h.y - g > rope) return Result::no("Too deep here for the anchor's line (" + std::to_string(int(rope)) + " m)");
  v->anchored = true;
  v->anchorAt = {h.x, g, h.z};
  return Result::yes("Anchor down");
}

Result SurvivalWorld::rightVessel(std::uint32_t vid) {
  if (player_.dead) return Result::no("");
  Vessel* v = vessel(vid);
  if (!v) return Result::no("Nothing there");
  if (!v->capsized()) return Result::no("It's upright");
  if (dist(v->middle(), player_.pos) > v->radius() + kReach) return Result::no("Too far away");
  v->right();
  return Result::yes("You heave it upright");
}

// ---- What's where -----------------------------------------------------------------------------------------------------

bool SurvivalWorld::raycastVessel(DVec3 o, DVec3 d, double maxM, std::uint32_t& vid, RayHit& hit) const {
  bool found = false;
  double best = maxM;
  for (const auto& v : vessels_) {
    // Only those the ray passes near.
    const DVec3 rel = sub(v->middle(), o);
    const double along = dot(rel, d);
    if (along < -v->radius() || along > best + v->radius()) continue;
    if (len(sub(rel, mul(d, along))) > v->radius() + 0.5) continue;
    const DVec3 lo = v->worldToTicks(o), ld = v->dirToLocal(d);
    RayHit h;
    if (!v->scene().raycast(lo, ld, h)) continue;
    const double tM = h.t * kTickM;
    if (tM > best) continue;
    best = tM;
    found = true;
    vid = v->id;
    hit = h;
    hit.t = tM;
    hit.point = add(lo, mul(ld, h.t));
  }
  return found;
}

bool SurvivalWorld::vesselSolid(DVec3 lo, DVec3 hi, double* top, std::uint32_t* vid) const {
  bool any = false;
  const DVec3 c = mul(add(lo, hi), 0.5);
  const double reach = len(sub(hi, lo));
  for (const auto& v : vessels_) {
    if (dist(c, v->middle()) > v->radius() + reach) continue;
    // The same box stood upright in the vessel's own frame, from the middle of its bottom: a body is about as wide
    // whichever way it faces, and a box turned with the vessel doesn't swell as the vessel heels or turns (one bounding
    // the world box's corners would, reaching into what's beside you and lifting you onto it).
    const DVec3 m = v->worldToTicks({(lo.x + hi.x) * 0.5, lo.y, (lo.z + hi.z) * 0.5});
    const double hx = (hi.x - lo.x) * 0.5 / kTickM, hz = (hi.z - lo.z) * 0.5 / kTickM, h = (hi.y - lo.y) / kTickM;
    const DVec3 mn{m.x - hx, m.y, m.z - hz}, mx{m.x + hx, m.y + h, m.z + hz};
    const TickBox b{{std::int64_t(std::floor(mn.x)), std::int64_t(std::floor(mn.y)), std::int64_t(std::floor(mn.z))},
                    {std::int64_t(std::ceil(mx.x)), std::int64_t(std::ceil(mx.y)), std::int64_t(std::ceil(mx.z))}};
    std::int64_t t = 0;
    bool hit = v->scene().solidIn(b, &t);
    for (const Station& s : stations_) {
      if (s.vessel != v->id) continue;
      const TickBox sb = stationTicks(s);
      if (!overlaps(sb, b)) continue;
      t = hit ? std::max(t, sb.max.y) : sb.max.y;
      hit = true;
    }
    if (!hit) continue;
    if (top) {
      const double y = v->ticksToWorld({(mn.x + mx.x) * 0.5, double(t), (mn.z + mx.z) * 0.5}).y;
      *top = any ? std::max(*top, y) : y;
    }
    if (vid) *vid = v->id;
    any = true;
  }
  return any;
}

std::uint32_t SurvivalWorld::vesselUnder(DVec3 feet, double depthM) const {
  for (const auto& v : vessels_) {
    if (dist(feet, v->middle()) > v->radius() + 0.5) continue;
    const DVec3 t = v->worldToTicks(feet);
    const TickBox b = v->bounds();
    if (t.y < double(b.min.y) || t.x < b.min.x - 3 || t.x > b.max.x + 3 || t.z < b.min.z - 3 || t.z > b.max.z + 3) continue;
    const std::int64_t x = std::int64_t(std::floor(t.x)), z = std::int64_t(std::floor(t.z));
    const std::int64_t y = std::int64_t(std::floor(t.y));
    const TickBox col{{x - 3, std::max(b.min.y, y - std::int64_t(depthM / kTickM)), z - 3}, {x + 3, y + 2, z + 3}};
    if (col.min.y < col.max.y && v->scene().solidIn(col)) return v->id;
    for (const Station& s : stations_)
      if (s.vessel == v->id && overlaps(stationTicks(s), col)) return v->id;
  }
  return 0;
}

// ---- Moving them on ---------------------------------------------------------------------------------------------------

void SurvivalWorld::updateVessels(float dt) {
  if (helm_ && (!vessel(helm_) || player_.dead)) helm_ = 0;
  for (auto& v : vessels_) {
    if (dist(v->middle(), player_.pos) > kVesselActiveM + v->radius()) continue;  // it waits for you
    VesselLoad crew{player_.pos, kCrewKg};
    const bool aboard = !player_.dead && (aboard_ == v->id || helm_ == v->id);
    v->step(dt, time_, vesselWorld_, aboard ? std::span<const VesselLoad>(&crew, 1) : std::span<const VesselLoad>());
  }
}

}  // namespace pb::survival
