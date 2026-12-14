#include "render/CreatureRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/util/Json.hpp"
#include "core/util/Utf8Path.hpp"
#include "scene/Obj.hpp"

using namespace foundry::compat;

namespace pb {

namespace {

constexpr float kPi = 3.14159265f;

bool loadObjMesh(const std::string& path, Mesh& out) {
  foundry::scene::ObjMesh obj;
  std::string err;
  if (!foundry::scene::loadObj(path, obj, err) || obj.positions.empty()) return false;
  Mesh m{};
  m.vertexCount = int(obj.positions.size() / 3);
  m.triangleCount = m.vertexCount / 3;
  const unsigned bytes = unsigned(obj.positions.size() * sizeof(float));
  m.vertices = static_cast<float*>(MemAlloc(bytes));
  m.normals = static_cast<float*>(MemAlloc(bytes));
  m.texcoords = static_cast<float*>(MemAlloc(unsigned(m.vertexCount * 2 * sizeof(float))));
  std::memcpy(m.vertices, obj.positions.data(), bytes);
  if (obj.normals.size() == obj.positions.size()) std::memcpy(m.normals, obj.normals.data(), bytes);
  UploadMesh(&m, false);
  out = m;
  return true;
}

Color mix(Color a, Color b, float t) {
  auto l = [t](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
  return {l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), a.a};
}

Color rgbOf(const json::Value& v) {
  if (!v.isArray() || v.size() != 3) return WHITE;
  return {(unsigned char)v.at(0).asInt(255), (unsigned char)v.at(1).asInt(255), (unsigned char)v.at(2).asInt(255), 255};
}

Vector3 vec(const json::Value& v) {
  if (!v.isArray() || v.size() != 3) return {0, 0, 0};
  return {float(v.at(0).asNumber()), float(v.at(1).asNumber()), float(v.at(2).asNumber())};
}

// Rotation by (pitch about X, then yaw about Y, then roll about Z) about point p.
Matrix about(Vector3 p, float pitch, float yaw, float roll = 0) {
  Matrix m = MatrixTranslate(-p.x, -p.y, -p.z);
  if (pitch != 0) m = MatrixMultiply(m, MatrixRotateX(pitch));
  if (yaw != 0) m = MatrixMultiply(m, MatrixRotateY(yaw));
  if (roll != 0) m = MatrixMultiply(m, MatrixRotateZ(roll));
  return MatrixMultiply(m, MatrixTranslate(p.x, p.y, p.z));
}

float approach(float v, float target, float dt, float rate = 6) { return v + (target - v) * std::min(1.0f, dt * rate); }

// Smoothed pose weights, per animal.
struct PoseState {
  float t = -1;
  float rest = 0, graze = 0, browse = 0, alert = 0, warn = 0, dead = 0;
};
std::unordered_map<std::uint32_t, PoseState> g_pose;

}  // namespace

int CreatureRenderer::meshFor(const std::string& rel, const std::string& root, std::string& errors) {
  auto it = byPath_.find(rel);
  if (it != byPath_.end()) return it->second;
  Mesh m{};
  int id = -1;
  if (loadObjMesh(u8string(u8path(root) / u8path(rel)), m)) {
    id = int(meshes_.size());
    meshes_.push_back(m);
  } else {
    errors += rel + ": can't load\n";
  }
  byPath_[rel] = id;
  return id;
}

bool CreatureRenderer::loadRig(const std::string& rel, const std::string& root, Rig& rig, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(u8string(u8path(root) / u8path(rel)), errors)) return false;
  const json::Value r = doc.root();
  if (r.str("format") != "polybrick.rig") {
    errors += rel + ": not a rig\n";
    return false;
  }
  rig.gait = r.str("gait", "walk");
  if (const json::Value b = r.get("body"); b.isArray()) rig.bodyWidth = float(b.at(0).asNumber(0.4));
  if (const json::Value s = r.get("size"); s.isArray()) rig.height = float(s.at(1).asNumber(1));
  std::unordered_map<std::string, int> index;
  float leg = 0;
  for (json::Value p : r.get("parts").items()) {
    Part part;
    part.name = p.str("name");
    const std::string role = p.str("role");
    const std::pair<const char*, Role> roles[] = {{"body", Role::Body}, {"neck", Role::Neck}, {"head", Role::Head},
                                                  {"leg", Role::Leg},   {"tail", Role::Tail}, {"trunk", Role::Trunk},
                                                  {"ear", Role::Ear},   {"claw", Role::Claw}, {"stinger", Role::Stinger}};
    for (auto& [id, ro] : roles)
      if (role == id) part.role = ro;
    const std::string parent = p.get("parent").isString() ? p.str("parent") : "";
    if (!parent.empty()) {
      auto it = index.find(parent);
      if (it == index.end()) {
        errors += rel + ": part " + part.name + " comes before its parent " + parent + "\n";
        return false;
      }
      part.parent = it->second;
    }
    part.pivot = vec(p.get("pivot"));
    part.phase = float(p.number("phase", 0));
    part.side = int(p.integer("side", 0));
    part.front = p.get("front").asBool(false);
    part.leaderOnly = p.get("leaderOnly").asBool(false);
    part.swingY = p.str("axis", "x") == "y";
    if (p.get("rear").isArray()) {
      part.hasRear = true;
      part.rear = vec(p.get("rear"));
    }
    if (part.role == Role::Leg) leg = std::max(leg, part.pivot.y);
    for (json::Value m : p.get("meshes").items())
      part.pieces.push_back({meshFor(m.str("mesh"), root, errors), rgbOf(m.get("color"))});
    index[part.name] = int(rig.parts.size());
    rig.parts.push_back(std::move(part));
  }
  for (json::Value m : r.get("far").items()) rig.far.push_back({meshFor(m.str("mesh"), root, errors), rgbOf(m.get("color"))});
  rig.legLength = leg > 0 ? leg : rig.height * 0.3f;
  rig.ok = !rig.parts.empty();
  return rig.ok;
}

bool CreatureRenderer::init(const life::SpeciesLibrary& species, const std::string& root, std::string& errors) {
  shutdown();
  for (const life::SpeciesDef& d : species.defs()) {
    Rig rig;
    if (!loadRig(d.model, root, rig, errors)) rig.ok = false;
    rigs_.push_back(std::move(rig));
  }
  fx_[0] = meshFor("art/creatures/models/fx_round_plate.obj", root, errors);
  fx_[1] = meshFor("art/creatures/models/fx_chip.obj", root, errors);
  fx_[2] = meshFor("art/creatures/models/fx_splat.obj", root, errors);
  ready_ = true;
  return errors.empty();
}

void CreatureRenderer::shutdown() {
  for (Mesh& m : meshes_) UnloadMesh(m);
  meshes_.clear();
  byPath_.clear();
  rigs_.clear();
  g_pose.clear();
  ready_ = false;
}

void CreatureRenderer::drawFx(BrickRenderer& r, Fx kind, Matrix t, Color c) {
  const int m = fx_[int(kind)];
  if (m >= 0) r.drawMesh(meshes_[std::size_t(m)], t, c, 0.35f);
}

void CreatureRenderer::draw(BrickRenderer& r, const life::Ecosystem& eco, const life::Creature& c, float distance,
                            float time, float tint, Color tintColor) {
  using life::Mode;
  if (!ready_ || c.species >= rigs_.size() || !rigs_[c.species].ok || c.mode == Mode::Burrowed) return;
  const Rig& rig = rigs_[c.species];
  const life::SpeciesDef& d = eco.species().def(c.species);
  const Mode m = c.mode;
  const bool scuttle = rig.gait == "scuttle", hop = rig.gait == "hop";
  const float idf = float(c.id % 97);

  // Smoothed weights, so poses blend instead of snapping.
  if (g_pose.size() > 1024) g_pose.clear();
  PoseState& st = g_pose[c.id];
  const float dt = st.t < 0 ? 1.0f : std::clamp(time - st.t, 0.0f, 0.2f);
  st.t = time;
  st.rest = approach(st.rest, (m == Mode::Rest || m == Mode::Sleep) ? 1.0f : 0.0f, dt, 3);
  st.graze = approach(st.graze, (m == Mode::Graze || m == Mode::Forage || m == Mode::Eat) ? 1.0f : 0.0f, dt, 4);
  st.browse = approach(st.browse, m == Mode::Browse && c.speed < 0.2f ? 1.0f : 0.0f, dt, 3);
  st.alert = approach(st.alert, (m == Mode::Alert || m == Mode::Freeze || m == Mode::Warn || m == Mode::Ambush) ? 1.0f : 0.0f, dt, 8);
  st.warn = approach(st.warn, m == Mode::Warn ? 1.0f : 0.0f, dt, 5);
  st.dead = approach(st.dead, c.alive() ? 0.0f : 1.0f, dt, 5);

  const float amp = c.speed < 0.05f ? 0.0f : 0.25f + 0.4f * std::clamp(c.speed / std::max(0.1f, d.run), 0.0f, 1.0f);
  const float g = c.gait;
  const float swing = c.windup >= 0 && d.attack.windup > 0 ? std::sin(kPi * std::clamp(c.windup / d.attack.windup, 0.0f, 1.0f)) : 0.0f;
  const bool kicks = d.has(life::kKick) && (m == Mode::Attack);
  const bool claws = d.attack.type == life::DamageType::Claw;

  // The whole animal: lowered to rest, lying on its side (or back) when dead, a hop, a lunge.
  float lift = 0, lunge = 0;
  if (hop) lift += std::abs(std::sin(g)) * rig.legLength * 0.6f * (amp > 0 ? 1.0f : 0.0f);
  else lift += std::abs(std::sin(g * 2)) * 0.02f * amp;
  lift -= rig.legLength * (scuttle ? 0.35f : 0.75f) * st.rest;
  lunge = swing * 0.12f * d.length;
  Matrix root = MatrixTranslate(0, lift, lunge);
  if (st.dead > 0.01f) {
    const float roll = (scuttle ? kPi : kPi * 0.5f) * st.dead;
    const float up = (scuttle ? rig.legLength * 0.8f : rig.bodyWidth * 0.5f - rig.legLength * 0.3f) * st.dead;
    root = MatrixMultiply(MatrixMultiply(MatrixRotateZ(roll), MatrixTranslate(0, up, 0)), MatrixTranslate(0, lift * (1 - st.dead), 0));
  }
  root = MatrixMultiply(MatrixMultiply(MatrixMultiply(root, MatrixScale(c.scale, c.scale, c.scale)), MatrixRotateY(c.yaw)),
                        MatrixTranslate(float(c.pos.x), float(c.pos.y), float(c.pos.z)));

  auto colourOf = [&](Color base) {
    Color col = tint > 0 ? mix(base, tintColor, tint) : base;
    col.a = 255;
    return col;
  };

  if (distance > 45 && !rig.far.empty()) {
    for (const Piece& p : rig.far)
      if (p.mesh >= 0) r.drawMesh(meshes_[std::size_t(p.mesh)], root, colourOf(p.color), 0.12f);
    return;
  }

  const bool hasNeck = std::any_of(rig.parts.begin(), rig.parts.end(), [](const Part& p) { return p.role == Role::Neck; });
  const float rear = d.has(life::kRear) ? -0.95f * st.warn : 0.0f;
  std::vector<Matrix> world(rig.parts.size());
  for (std::size_t i = 0; i < rig.parts.size(); ++i) {
    const Part& p = rig.parts[i];
    float pitch = 0, yaw = 0, roll = 0;
    const float live = 1 - st.dead;
    switch (p.role) {
      case Role::Body:
        break;
      case Role::Leg: {
        const float ph = g + p.phase * 2 * kPi;
        if (p.swingY) {
          yaw = std::sin(ph) * amp * 0.8f * float(p.side);
          roll = std::max(0.0f, std::cos(ph)) * 0.25f * amp * float(p.side);
        } else if (hop) {
          pitch = std::sin(p.front ? g : g + kPi) * amp * 0.9f;
        } else {
          pitch = std::sin(ph) * amp;
        }
        // Folded under to rest.
        if (!p.swingY) pitch = pitch * (1 - st.rest) + (p.front ? -1.4f : 1.4f) * st.rest;
        // Rearing: the hind legs stay planted, the front ones dangle.
        if (!p.front) pitch -= rear;
        else pitch += rear * 0.4f;
        if (kicks && !p.front) pitch += 1.2f * swing;
        if (claws && p.front && p.side < 0) pitch -= 1.3f * swing;
        if (m == Mode::Warn && d.has(life::kCharge) && p.front && p.side > 0) pitch -= 0.6f * std::max(0.0f, std::sin(time * 9));
        pitch *= live;
        yaw *= live;
        roll *= live;
        break;
      }
      case Role::Neck:
        pitch = 0.95f * st.graze - 0.3f * st.browse - 0.15f * st.alert + 0.05f * std::sin(g * 2) * amp;
        pitch += 0.4f * st.rest;
        break;
      case Role::Head:
        if (hasNeck) pitch = 0.25f * st.graze - 0.25f * st.browse;
        else pitch = 0.6f * st.graze - 0.35f * st.browse;
        pitch += 0.08f * std::sin(time * 8 + idf) * st.graze;              // chewing
        pitch += 0.35f * st.rest * (m == Mode::Sleep ? 1.0f : 0.4f) - 0.2f * st.alert;
        pitch += 0.4f * swing * (d.attack.type == life::DamageType::Bite || d.attack.type == life::DamageType::Pierce ? 1.0f : 0.3f);
        if (m == Mode::Warn && d.has(life::kRoar)) pitch -= 0.45f;
        if (m == Mode::Warn && d.has(life::kCharge)) pitch += 0.35f;
        // Looking about while idle.
        if (m == Mode::Idle || m == Mode::Rest) yaw = 0.35f * std::sin(time * 0.45f + idf);
        pitch *= live;
        yaw *= live;
        break;
      case Role::Tail:
        yaw = std::sin(time * (2.2f + amp * 4) + idf) * (0.22f + amp * 0.3f) * live;
        if (m == Mode::Flee) pitch = -0.7f;  // a white flag going up
        break;
      case Role::Trunk:
        pitch = 0.12f * std::sin(time * 1.3f + idf) - 0.7f * st.browse - 0.3f * st.graze;
        if (d.has(life::kTrumpet)) pitch -= 2.1f * st.warn;
        pitch -= 0.9f * swing;
        pitch *= live;
        break;
      case Role::Ear:
        yaw = float(p.side) * (0.08f + 0.1f * std::sin(time * 1.6f + idf) + 0.85f * st.warn) * live;
        break;
      case Role::Claw:
        yaw = float(p.side) * 0.22f * std::sin(time * 9 + idf) * ((m == Mode::Chase || m == Mode::Attack) ? 1.0f : 0.15f);
        pitch = -0.4f * swing;
        yaw *= live;
        break;
      case Role::Stinger:
        pitch = (0.06f * std::sin(time * 2 + idf) + 0.9f * swing) * live;
        break;
      case Role::Decor:
        break;
    }
    Matrix local = about(p.pivot, pitch, yaw, roll);
    if (p.role == Role::Body) {
      if (p.hasRear && rear != 0) local = about(p.rear, rear, 0);
      else if (m == Mode::Chase || m == Mode::Charge) local = about(p.pivot, 0.05f, 0);
    }
    world[i] = MatrixMultiply(local, p.parent >= 0 ? world[std::size_t(p.parent)] : root);
    if (p.leaderOnly && !c.leader) continue;
    for (const Piece& pc : p.pieces)
      if (pc.mesh >= 0) r.drawMesh(meshes_[std::size_t(pc.mesh)], world[i], colourOf(pc.color), 0.12f);
  }
}

}  // namespace pb
