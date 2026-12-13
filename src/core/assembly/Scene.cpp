#include "core/assembly/Scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace pb {

namespace {

constexpr std::int64_t kCell = 80;  // spatial hash cell: 8 x 8 studs, 20 plates

bool overlaps(const TickBox& a, const TickBox& b) {
  return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z &&
         b.min.z < a.max.z;
}

std::uint64_t cellKey(std::int64_t x, std::int64_t y, std::int64_t z) {
  const std::uint64_t m = 0x1FFFFF;  // 21 bits each: +-1 million cells (+-24 km) per axis
  return ((std::uint64_t(x) & m) << 42) | ((std::uint64_t(y) & m) << 21) | (std::uint64_t(z) & m);
}

// The volume a connector pushes into a mating part: `depth` ticks along its direction, `radius` ticks around it.
TickBox keepoutBox(IVec3 pos, Dir dir, int radius, int depth) {
  IVec3 v = dirVector(dir);
  TickBox b{pos - IVec3{radius, radius, radius}, pos + IVec3{radius, radius, radius}};
  auto axis = [&](std::int64_t d, std::int64_t p, std::int64_t& lo, std::int64_t& hi) {
    if (d > 0) { lo = p; hi = p + depth; }
    else if (d < 0) { lo = p - depth; hi = p; }
  };
  axis(v.x, pos.x, b.min.x, b.max.x);
  axis(v.y, pos.y, b.min.y, b.max.y);
  axis(v.z, pos.z, b.min.z, b.max.z);
  return b;
}

bool isGroundStud(std::int64_t x, std::int64_t z) { return floorMod(x, kTicksPerStud) == 5 && floorMod(z, kTicksPerStud) == 5; }

struct Fnv {
  std::uint64_t h = 0xcbf29ce484222325ull;
  void bytes(const void* p, std::size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (std::size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 0x100000001b3ull; }
  }
  void i64(std::int64_t v) { bytes(&v, sizeof v); }
  void str(const std::string& s) { i64(std::int64_t(s.size())); bytes(s.data(), s.size()); }
};

}  // namespace

std::size_t Scene::ConnKeyHash::operator()(const ConnKey& k) const {
  std::uint64_t h = std::uint64_t(k.x) * 0x9E3779B97F4A7C15ull;
  h ^= std::uint64_t(k.y) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
  h ^= std::uint64_t(k.z) * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
  h ^= std::uint64_t(k.dir) + (h << 6) + (h >> 2);
  return std::size_t(h);
}

Scene::Scene(const PartLibrary& lib) : lib_(&lib), studType_(lib.findConnectorType("pb:stud")) {}

const PartInstance* Scene::find(PartId id) const {
  auto it = slot_.find(id);
  return it == slot_.end() ? nullptr : &parts_[it->second];
}

const std::vector<Connection>& Scene::connectionsOf(PartId id) const {
  static const std::vector<Connection> none;
  auto it = links_.find(id);
  return it == links_.end() ? none : it->second;
}

bool Scene::connectorUsed(PartId id, std::uint16_t conn) const {
  for (const Connection& c : connectionsOf(id))
    if ((c.a == id && c.connA == conn) || (c.b == id && c.connB == conn)) return true;
  return false;
}

std::vector<PartId> Scene::assemblyOf(PartId id) const {
  std::vector<PartId> out;
  if (!find(id)) return out;
  std::unordered_map<PartId, bool> seen{{id, true}};
  out.push_back(id);
  for (std::size_t i = 0; i < out.size(); ++i)
    for (const Connection& c : connectionsOf(out[i])) {
      PartId other = c.a == out[i] ? c.b : c.a;
      if (other != kGround && !seen[other]) {
        seen[other] = true;
        out.push_back(other);
      }
    }
  return out;
}

TickBox Scene::worldBounds(const PartInstance& p) const { return place(lib_->part(p.def).bounds, p.rot, p.pos); }

WorldConnector Scene::worldConnector(const PartInstance& p, std::uint16_t conn) const {
  const ConnectorDef& c = lib_->part(p.def).connectors[conn];
  return {c.type, p.rot.apply(c.pos) + p.pos, rotate(p.rot, c.dir)};
}

void Scene::worldConnectors(const PartInstance& p, std::vector<WorldConnector>& out) const {
  const PartDef& d = lib_->part(p.def);
  out.clear();
  out.reserve(d.connectors.size());
  for (std::uint16_t i = 0; i < d.connectors.size(); ++i) out.push_back(worldConnector(p, i));
}

void Scene::boxesOf(const PartInstance& p, std::vector<BoxEntry>& out) const {
  const PartDef& d = lib_->part(p.def);
  out.clear();
  for (const TickBox& s : d.solids) out.push_back({p.id, place(s, p.rot, p.pos), kNone16});
  for (std::uint16_t i = 0; i < d.connectors.size(); ++i) {
    const ConnectorType& t = lib_->connectorType(d.connectors[i].type);
    if (t.keepoutDepth <= 0) continue;
    WorldConnector wc = worldConnector(p, i);
    out.push_back({p.id, keepoutBox(wc.pos, wc.dir, t.keepoutRadius, t.keepoutDepth), i});
  }
}

template <class F>
void Scene::forCells(const TickBox& b, F&& f) const {
  for (std::int64_t x = floorDiv(b.min.x, kCell); x <= floorDiv(b.max.x - 1, kCell); ++x)
    for (std::int64_t y = floorDiv(b.min.y, kCell); y <= floorDiv(b.max.y - 1, kCell); ++y)
      for (std::int64_t z = floorDiv(b.min.z, kCell); z <= floorDiv(b.max.z - 1, kCell); ++z) f(cellKey(x, y, z));
}

PlacementResult Scene::evaluate(const Placement& p, const PlacementOptions& opt) const {
  PlacementResult r;
  if (p.def >= lib_->partCount()) {
    r.reason = "unknown part";
    return r;
  }
  auto ignored = [&](PartId id) { return std::find(opt.ignore.begin(), opt.ignore.end(), id) != opt.ignore.end(); };
  PartInstance cand{0, p.def, p.frame, p.pos, p.rot};

  // Connections: each connector of the new part mates with at most one free connector facing it at the same point.
  std::vector<WorldConnector> wcs;
  worldConnectors(cand, wcs);
  for (std::uint16_t i = 0; i < wcs.size(); ++i) {
    const WorldConnector& wc = wcs[i];
    bool mated = false;
    auto it = connectors_.find({wc.pos.x, wc.pos.y, wc.pos.z, opposite(wc.dir)});
    if (it != connectors_.end())
      for (const ConnRef& ref : it->second) {
        if (ignored(ref.part) || connectorUsed(ref.part, ref.conn)) continue;
        const PartInstance* other = find(ref.part);
        const ConnectionRule* rule = lib_->rule(wc.type, lib_->part(other->def).connectors[ref.conn].type);
        if (!rule) continue;
        r.connections.push_back({0, i, ref.part, ref.conn, rule->kind});
        mated = true;
        break;
      }
    if (!mated && groundEnabled && studType_ != kNone16 && wc.dir == Dir::NegY && wc.pos.y == 0 &&
        isGroundStud(wc.pos.x, wc.pos.z))
      if (const ConnectionRule* rule = lib_->rule(wc.type, studType_)) r.connections.push_back({0, i, kGround, 0, rule->kind});
  }
  auto matedWith = [&](PartId other, std::uint16_t otherConn) {
    for (const Connection& c : r.connections)
      if (c.b == other && c.connB == otherConn) return true;
    return false;
  };
  auto ownMated = [&](std::uint16_t conn, PartId other) {
    for (const Connection& c : r.connections)
      if (c.connA == conn && c.b == other) return true;
    return false;
  };
  auto block = [&](PartId id) {
    if (std::find(r.blockers.begin(), r.blockers.end(), id) == r.blockers.end()) r.blockers.push_back(id);
  };

  // Intersections. Solid boxes may not overlap. A stud's keep-out volume may reach into another part only where it
  // plugs into that part's matching anti-stud.
  std::vector<BoxEntry> boxes;
  boxesOf(cand, boxes);
  for (const BoxEntry& cb : boxes) {
    forCells(cb.box, [&](std::uint64_t key) {
      auto it = cells_.find(key);
      if (it == cells_.end()) return;
      for (const BoxEntry& e : it->second) {
        if (ignored(e.part) || !overlaps(cb.box, e.box)) continue;
        const bool candSolid = cb.conn == kNone16, otherSolid = e.conn == kNone16;
        if (candSolid && otherSolid) block(e.part);
        else if (candSolid && !matedWith(e.part, e.conn)) block(e.part);
        else if (!candSolid && otherSolid && !ownMated(cb.conn, e.part)) block(e.part);
        else if (!candSolid && !otherSolid) block(e.part);
      }
    });
    if (!groundEnabled) continue;
    if (cb.box.min.y < 0) {
      block(kGround);
      continue;
    }
    // The ground's own studs stick up 2 ticks at every stud centre.
    if (cb.conn == kNone16 && cb.box.min.y < 2 && studType_ != kNone16) {
      const ConnectorType& st = lib_->connectorType(studType_);
      const std::int64_t rad = st.keepoutRadius;
      for (std::int64_t sx = floorDiv(cb.box.min.x - 5 + rad, 10); sx * 10 + 5 - rad < cb.box.max.x; ++sx)
        for (std::int64_t sz = floorDiv(cb.box.min.z - 5 + rad, 10); sz * 10 + 5 - rad < cb.box.max.z; ++sz) {
          const std::int64_t cx = sx * 10 + 5, cz = sz * 10 + 5;
          TickBox stud{{cx - rad, 0, cz - rad}, {cx + rad, st.keepoutDepth, cz + rad}};
          if (!overlaps(cb.box, stud)) continue;
          bool ok = false;
          for (const Connection& c : r.connections)
            if (c.b == kGround && wcs[c.connA].pos.x == cx && wcs[c.connA].pos.z == cz) ok = true;
          if (!ok) block(kGround);
        }
    }
  }

  if (!r.blockers.empty()) {
    r.reason = r.blockers.size() == 1 && r.blockers[0] == kGround ? "would go into the ground"
                                                                  : "would intersect another part";
  } else if (opt.requireConnection && r.connections.empty()) {
    r.reason = "not connected to anything";
  } else {
    r.valid = true;
  }
  return r;
}

void Scene::index(const PartInstance& p) {
  const PartDef& d = lib_->part(p.def);
  for (std::uint16_t i = 0; i < d.connectors.size(); ++i) {
    WorldConnector wc = worldConnector(p, i);
    connectors_[{wc.pos.x, wc.pos.y, wc.pos.z, wc.dir}].push_back({p.id, i});
  }
  std::vector<BoxEntry> boxes;
  boxesOf(p, boxes);
  for (const BoxEntry& b : boxes) forCells(b.box, [&](std::uint64_t key) { cells_[key].push_back(b); });
}

void Scene::unindex(const PartInstance& p) {
  const PartDef& d = lib_->part(p.def);
  for (std::uint16_t i = 0; i < d.connectors.size(); ++i) {
    WorldConnector wc = worldConnector(p, i);
    auto it = connectors_.find({wc.pos.x, wc.pos.y, wc.pos.z, wc.dir});
    if (it == connectors_.end()) continue;
    auto& v = it->second;
    v.erase(std::remove_if(v.begin(), v.end(), [&](const ConnRef& r) { return r.part == p.id && r.conn == i; }), v.end());
    if (v.empty()) connectors_.erase(it);
  }
  std::vector<BoxEntry> boxes;
  boxesOf(p, boxes);
  for (const BoxEntry& b : boxes)
    forCells(b.box, [&](std::uint64_t key) {
      auto it = cells_.find(key);
      if (it == cells_.end()) return;
      auto& v = it->second;
      v.erase(std::remove_if(v.begin(), v.end(), [&](const BoxEntry& e) { return e.part == p.id; }), v.end());
      if (v.empty()) cells_.erase(it);
    });
}

bool Scene::addPart(const PartInstance& p, const PlacementOptions& opt, std::string* reason) {
  if (p.id == kGround || slot_.count(p.id)) {
    if (reason) *reason = "part id is zero or already in use";
    return false;
  }
  if (p.def >= lib_->partCount() || p.color >= lib_->colorCount() || p.material >= lib_->materialCount()) {
    if (reason) *reason = "unknown part, colour or material";
    return false;
  }
  PlacementResult r = evaluate({p.def, p.frame, p.pos, p.rot}, opt);
  if (!r.valid) {
    if (reason) *reason = r.reason;
    return false;
  }
  slot_[p.id] = std::uint32_t(parts_.size());
  parts_.push_back(p);
  index(p);
  for (Connection c : r.connections) {
    c.a = p.id;
    links_[p.id].push_back(c);
    if (c.b != kGround) links_[c.b].push_back(c);
    ++connectionCount_;
  }
  if (p.id >= nextId_) nextId_ = p.id + 1;
  events_.push_back({EventType::PartAdded, p.id});
  return true;
}

bool Scene::removePart(PartId id, PartInstance* removed) {
  auto it = slot_.find(id);
  if (it == slot_.end()) return false;
  const PartInstance p = parts_[it->second];
  if (removed) *removed = p;
  auto lit = links_.find(id);
  if (lit != links_.end()) {
    for (const Connection& c : lit->second) {
      PartId other = c.a == id ? c.b : c.a;
      if (other != kGround) {
        auto& v = links_[other];
        v.erase(std::remove_if(v.begin(), v.end(), [&](const Connection& o) { return o.a == id || o.b == id; }), v.end());
        if (v.empty()) links_.erase(other);
      }
      --connectionCount_;
    }
    links_.erase(id);
  }
  unindex(p);
  std::uint32_t s = it->second;
  slot_.erase(it);
  if (s != parts_.size() - 1) {
    parts_[s] = parts_.back();
    slot_[parts_[s].id] = s;
  }
  parts_.pop_back();
  events_.push_back({EventType::PartRemoved, id});
  return true;
}

bool Scene::setColor(PartId id, ColorIndex c) {
  auto it = slot_.find(id);
  if (it == slot_.end() || c >= lib_->colorCount()) return false;
  parts_[it->second].color = c;
  events_.push_back({EventType::PartChanged, id});
  return true;
}

void Scene::clear() {
  for (const PartInstance& p : parts_) events_.push_back({EventType::PartRemoved, p.id});
  parts_.clear();
  slot_.clear();
  links_.clear();
  connectors_.clear();
  cells_.clear();
  connectionCount_ = 0;
  nextId_ = 1;
}

std::vector<Event> Scene::takeEvents() {
  std::vector<Event> out;
  out.swap(events_);
  return out;
}

bool Scene::raycast(DVec3 o, DVec3 d, RayHit& hit, std::span<const PartId> ignore) const {
  double best = std::numeric_limits<double>::infinity();
  bool found = false;
  auto test = [&](const TickBox& b, PartId id) {
    double t0 = 0, t1 = best;
    int axis = -1;
    bool negSide = false;
    const double O[3] = {o.x, o.y, o.z}, D[3] = {d.x, d.y, d.z};
    const double lo[3] = {double(b.min.x), double(b.min.y), double(b.min.z)};
    const double hi[3] = {double(b.max.x), double(b.max.y), double(b.max.z)};
    for (int k = 0; k < 3; ++k) {
      if (std::fabs(D[k]) < 1e-12) {
        if (O[k] < lo[k] || O[k] > hi[k]) return;
        continue;
      }
      double a = (lo[k] - O[k]) / D[k], c = (hi[k] - O[k]) / D[k];
      bool enterLow = a < c;  // entering through the low face
      if (!enterLow) std::swap(a, c);
      if (a > t0) { t0 = a; axis = k; negSide = enterLow; }
      if (c < t1) t1 = c;
      if (t0 > t1) return;
    }
    if (axis < 0 || t0 >= best) return;  // started inside, or not nearer
    best = t0;
    found = true;
    hit.part = id;
    hit.t = t0;
    hit.face = axis == 0 ? (negSide ? Dir::NegX : Dir::PosX) : axis == 1 ? (negSide ? Dir::NegY : Dir::PosY)
                                                                         : (negSide ? Dir::NegZ : Dir::PosZ);
  };
  for (const PartInstance& p : parts_) {
    if (std::find(ignore.begin(), ignore.end(), p.id) != ignore.end()) continue;
    TickBox wb = worldBounds(p);
    // Cheap reject with the whole part before testing its solids.
    double save = best;
    bool saveFound = found;
    RayHit saveHit = hit;
    test(wb, p.id);
    if (!found || hit.part != p.id) continue;
    best = save;
    found = saveFound;
    hit = saveHit;
    for (const TickBox& s : lib_->part(p.def).solids) test(place(s, p.rot, p.pos), p.id);
  }
  if (groundEnabled && d.y < 0 && o.y > 0) {
    double t = -o.y / d.y;
    if (t < best) {
      best = t;
      found = true;
      hit.part = kGround;
      hit.t = t;
      hit.face = Dir::PosY;
    }
  }
  if (found) hit.point = {o.x + d.x * hit.t, o.y + d.y * hit.t, o.z + d.z * hit.t};
  return found;
}

std::uint64_t Scene::stateHash() const {
  Fnv f;
  f.i64(nextId_);
  std::vector<const PartInstance*> sorted;
  for (const PartInstance& p : parts_) sorted.push_back(&p);
  std::sort(sorted.begin(), sorted.end(), [](auto* a, auto* b) { return a->id < b->id; });
  for (const PartInstance* p : sorted) {
    f.i64(p->id);
    f.str(lib_->part(p->def).id);
    f.i64(p->frame);
    f.i64(p->pos.x); f.i64(p->pos.y); f.i64(p->pos.z);
    f.i64(p->rot.index());
    f.str(lib_->color(p->color).id);
    f.str(lib_->material(p->material).id);
    f.i64(p->flags);
  }
  std::vector<std::array<std::int64_t, 4>> conns;
  for (const auto& [id, list] : links_)
    for (const Connection& c : list)
      if (c.a == id) {  // each connection once, written the same way whichever end was placed first
        if (c.b != kGround && c.b < c.a) conns.push_back({c.b, c.connB, c.a, c.connA});
        else conns.push_back({c.a, c.connA, c.b, c.connB});
      }
  std::sort(conns.begin(), conns.end());
  for (const auto& c : conns)
    for (std::int64_t v : c) f.i64(v);
  return f.h;
}

}  // namespace pb
