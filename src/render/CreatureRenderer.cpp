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

float smooth01(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

float wrapPi(float a) {
  while (a > kPi) a -= 2 * kPi;
  while (a < -kPi) a += 2 * kPi;
  return a;
}

// Smoothed pose weights, per animal.
struct PoseState {
  float t = -1;
  float rest = 0, graze = 0, browse = 0, alert = 0, warn = 0, dead = 0, charge = 0;
  float fly = 0, swim = 0, fan = 0;  // birds: on the wing, afloat, tail fanned
  float cock = 0, hit = 0;       // the attack: drawing back, and the blow itself
  float yaw = 0, turn = 0;       // last facing, and how fast it's turning (radians per second, smoothed)
  float step = 0;                // extra walk-cycle phase from turning on the spot
};

// How far through an attack it is: 0..1 the windup (the blow lands at 1), 1..2 the follow-through; < 0 none.
constexpr float kRecover = 0.45f;
float attackPhase(const life::Creature& c, const life::SpeciesDef& d) {
  if (c.windup >= 0 && d.attack.windup > 0) return std::clamp(c.windup / d.attack.windup, 0.0f, 1.0f);
  if (c.struck < kRecover) return 1 + c.struck / kRecover;
  return -1;
}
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
                                                  {"leg", Role::Leg},   {"shin", Role::Shin}, {"tail", Role::Tail},
                                                  {"trunk", Role::Trunk}, {"ear", Role::Ear}, {"claw", Role::Claw},
                                                  {"stinger", Role::Stinger}, {"wing", Role::Wing}};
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
    part.maleOnly = p.get("maleOnly").asBool(false);
    part.femaleOnly = p.get("femaleOnly").asBool(false);
    part.swingY = p.str("axis", "x") == "y";
    if (p.get("rear").isArray()) {
      part.hasRear = true;
      part.rear = vec(p.get("rear"));
    }
    if (part.role == Role::Leg) leg = std::max(leg, part.pivot.y);
    for (json::Value m : p.get("meshes").items())
      part.pieces.push_back({meshFor(m.str("mesh"), root, errors), rgbOf(m.get("color")), m.str("group") == "wool"});
    index[part.name] = int(rig.parts.size());
    rig.parts.push_back(std::move(part));
  }
  for (json::Value m : r.get("far").items())
    rig.far.push_back({meshFor(m.str("mesh"), root, errors), rgbOf(m.get("color")), m.str("group") == "wool"});
  rig.legLength = leg > 0 ? leg : rig.height * 0.3f;
  // The hips: the middle of the front legs' joints, and of the hind legs'.
  int nf = 0, nh = 0;
  for (const Part& p : rig.parts) {
    if (p.role == Role::Shin) rig.knees = true;
    if (p.role != Role::Leg) continue;
    Vector3& h = p.front ? rig.frontHip : rig.hindHip;
    h = {h.x + p.pivot.x, h.y + p.pivot.y, h.z + p.pivot.z};
    ++(p.front ? nf : nh);
  }
  if (nf) rig.frontHip = {rig.frontHip.x / nf, rig.frontHip.y / nf, rig.frontHip.z / nf};
  if (nh) rig.hindHip = {rig.hindHip.x / nh, rig.hindHip.y / nh, rig.hindHip.z / nh};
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
  using life::AttackStyle;
  using life::Mode;
  if (!ready_ || c.species >= rigs_.size() || !rigs_[c.species].ok || c.mode == Mode::Burrowed) return;
  const Rig& rig = rigs_[c.species];
  const life::SpeciesDef& d = eco.species().def(c.species);
  const Mode m = c.mode;
  const bool scuttle = rig.gait == "scuttle", hop = rig.gait == "hop", waddle = rig.gait == "waddle";
  const bool bird = d.flies();
  const float idf = float(c.id % 97);

  // Smoothed weights, so poses blend instead of snapping.
  if (g_pose.size() > 1024) g_pose.clear();
  PoseState& st = g_pose[c.id];
  const bool first = st.t < 0;
  const float dt = first ? 1.0f : std::clamp(time - st.t, 0.0f, 0.2f);
  st.t = time;
  st.rest = approach(st.rest, (m == Mode::Rest || m == Mode::Sleep) ? 1.0f : 0.0f, dt, 3);
  st.graze = approach(st.graze, (m == Mode::Graze || m == Mode::Forage || m == Mode::Eat) ? 1.0f : 0.0f, dt, 4);
  st.browse = approach(st.browse, m == Mode::Browse && c.speed < 0.2f ? 1.0f : 0.0f, dt, 3);
  st.alert = approach(st.alert, (m == Mode::Alert || m == Mode::Freeze || m == Mode::Warn || m == Mode::Ambush) ? 1.0f : 0.0f, dt, 8);
  st.warn = approach(st.warn, m == Mode::Warn ? 1.0f : 0.0f, dt, 5);
  st.dead = approach(st.dead, c.alive() ? 0.0f : 1.0f, dt, 5);
  st.charge = approach(st.charge, m == Mode::Charge || (m == Mode::Attack && d.has(life::kCharge)) ? 1.0f : 0.0f, dt, 5);
  st.fly = approach(st.fly, c.flying && c.alive() ? 1.0f : 0.0f, dt, 6);
  st.swim = approach(st.swim, c.swimming && !c.flying && c.alive() ? 1.0f : 0.0f, dt, 4);
  st.fan = approach(st.fan, d.has(life::kFan) && c.leader && c.alive() && !c.flying && (m == Mode::Idle || m == Mode::Warn || m == Mode::Graze || m == Mode::Forage) ? 1.0f : 0.0f, dt, 2);
  if (m == Mode::Perch) st.rest = approach(st.rest, 0.6f, dt, 3);
  // Turning on the spot: it steps round instead of spinning on stiff legs.
  const float yawRate = first ? 0.0f : wrapPi(c.yaw - st.yaw) / std::max(dt, 1e-3f);
  st.yaw = c.yaw;
  st.turn = approach(st.turn, std::abs(yawRate), dt, 8);
  const float turnAmp = c.speed < 0.6f && c.alive() ? std::clamp((st.turn - 0.25f) * 0.14f, 0.0f, 0.3f) : 0.0f;
  st.step = std::fmod(st.step + st.turn * dt * 2.2f * (turnAmp > 0 ? 1.0f : 0.0f), 2 * kPi);

  // The attack: the animal draws back (cock), then the blow lands (hit) and it follows through.
  const float a = poseOverride >= 0 ? poseOverride : attackPhase(c, d);
  const float cockT = a < 0 || a >= 1 ? 0.0f : smooth01(0.0f, 0.6f, a) * (1 - smooth01(0.72f, 1.0f, a));
  const float hitT = a < 0 ? 0.0f : a < 1 ? smooth01(0.66f, 1.0f, a) : 1 - smooth01(1.15f, 2.0f, a);
  st.cock = poseOverride >= 0 || first ? cockT : approach(st.cock, cockT, dt, 30);
  st.hit = poseOverride >= 0 || first ? hitT : approach(st.hit, hitT, dt, 30);
  const float cock = st.cock * (1 - st.dead), hit = st.hit * (1 - st.dead);
  const AttackStyle style = d.attack.style;
  // A swiper alternates paws.
  const int paw = ((a >= 0 && a < 1 ? c.strikes : c.strikes + 1) % 2) ? 1 : -1;

  // The walk: a trot at a walk, a gallop (front pair, then hind pair) when it runs; longer, higher swings the faster
  // it goes.
  const float run = std::clamp(c.speed / std::max(0.1f, d.run), 0.0f, 1.0f);
  float amp = c.speed < 0.05f ? 0.0f : 0.22f + 0.45f * run;
  amp = std::max(amp, turnAmp);
  const float g = std::fmod(c.gait + st.step, 2 * kPi);
  const float gallop = scuttle || hop ? 0.0f : smooth01(d.walk * 2.4f, std::max(d.walk * 2.6f, d.run * 0.7f), c.speed);

  // The whole animal: lowered to rest, lying on its side (or back) when dead, a hop, a lunge.
  float lift = 0, lunge = 0;
  // A bird's wings: folded on the ground, spread and beating in the air (slow, shallow strokes in a glide), a quick
  // flutter as it flees on foot or lands; a buffeting swan has them out.
  const float flapT = std::sin(c.flap);
  float wingSpread = st.fly, wingBeat = (0.25f + 0.55f * flapT) * (1 - 0.6f * c.glide) * st.fly;
  if (bird && c.alive() && !c.flying && (m == Mode::Flee || m == Mode::Alert)) {
    wingSpread = std::max(wingSpread, 0.5f);
    wingBeat += 0.5f * std::sin(time * 22 + idf);
  }
  if (hop) lift += std::abs(std::sin(g)) * rig.legLength * 0.6f * (amp > 0 ? 1.0f : 0.0f);
  else {
    lift += (0.5f + 0.5f * std::cos(2 * g)) * rig.legLength * 0.05f * amp * (1 - gallop);
    lift += std::max(0.0f, std::sin(g + 0.6f)) * rig.legLength * 0.14f * gallop;
  }
  lift -= rig.legLength * (scuttle ? 0.35f : rig.knees ? 0.72f : 0.75f) * st.rest;
  // The body tips: front up about the hind hips (rearing, a swipe, tossing its head), or hindquarters up about the
  // front hips (a kick); and rocks with a gallop.
  float bodyRear = d.has(life::kRear) ? -0.95f * st.warn : 0.0f;  // < 0: front up
  float bodyFront = 0;                                            // > 0: hindquarters up
  float bodyRock = 0.08f * gallop * std::sin(g + 0.4f) + (m == Mode::Chase || m == Mode::Charge ? 0.05f : 0.0f);
  const float bodyRoll = waddle && c.speed > 0.05f && c.alive() && !c.flying && !c.swimming ? 0.14f * std::sin(g) : 0.0f;
  float neckAdd = 0, headAdd = 0, headYaw = 0, tailAdd = 0, trunkAdd = 0, earAdd = 0;
  // Per leg (front left, front right, hind left, hind right): extra swing at the hip, sideways, and bend at the knee.
  float legAdd[4] = {}, legRoll[4] = {}, shinAdd[4] = {};
  auto legIndex = [](const Part& p) { return (p.front ? 0 : 2) + (p.side > 0 ? 1 : 0); };
  switch (style) {
    case AttackStyle::Swipe: {
      // Rears a little, lifts one paw high and out, then rakes it down and across.
      bodyRear += (d.has(life::kRear) ? -0.45f : -0.3f) * cock - 0.1f * hit;
      const int i = paw < 0 ? 0 : 1, o = 1 - i;
      legAdd[i] += -2.1f * cock - 0.75f * hit;
      legRoll[i] += float(paw) * (0.5f * cock - 0.6f * hit);
      shinAdd[i] += 1.3f * cock + 0.1f * hit;
      legAdd[o] += -0.45f * cock;
      shinAdd[o] += 0.6f * cock;
      headAdd += -0.3f * cock + 0.25f * hit;
      headYaw += float(paw) * (0.25f * cock - 0.15f * hit);
      tailAdd += -0.4f * cock;
      lunge += 0.1f * hit * d.length;
      break;
    }
    case AttackStyle::Kick:
      // Head down, weight onto the front legs, hind legs drawn up, then both lash out behind.
      bodyFront += 0.1f * cock + 0.3f * hit;
      for (int i = 2; i < 4; ++i) {
        legAdd[i] += -0.55f * cock + 1.45f * hit;
        shinAdd[i] += -1.1f * cock + 0.15f * hit;
      }
      legAdd[0] += 0.1f * hit;
      legAdd[1] += 0.1f * hit;
      neckAdd += 0.4f * cock + 0.6f * hit;
      headAdd += 0.15f * hit;
      tailAdd += -0.9f * hit;
      lunge -= 0.04f * hit * d.length;
      break;
    case AttackStyle::Gore:
      // Charges head low, dips its tusks under you, then throws its head up and forward.
      headAdd += 0.25f * st.charge + 0.5f * cock - 1.0f * hit;
      neckAdd += 0.2f * st.charge;
      trunkAdd += 0.5f * st.charge * (1 - hit) - 0.9f * hit;
      earAdd += 0.9f * st.charge;
      bodyRear += 0.04f * cock - 0.16f * hit;
      legAdd[0] += -0.3f * hit;
      legAdd[1] += -0.4f * hit;
      shinAdd[0] += 0.5f * hit;
      shinAdd[1] += 0.6f * hit;
      lunge += 0.15f * hit * d.length;
      break;
    case AttackStyle::Bite:
      // Draws back with its jaws up, then lunges and snaps down.
      headAdd += -0.35f * cock + 0.45f * hit;
      neckAdd += 0.2f * hit;
      legAdd[0] += -0.3f * hit;
      legAdd[1] += -0.3f * hit;
      lunge += (-0.05f * cock + 0.18f * hit) * d.length;
      break;
    case AttackStyle::Sting:
      lunge += 0.05f * hit * d.length;
      break;
    case AttackStyle::Peck:
      // The neck draws back, then the head jabs down and forward.
      neckAdd += -0.35f * cock + 0.5f * hit;
      headAdd += -0.3f * cock + 0.6f * hit;
      lunge += (-0.04f * cock + 0.12f * hit) * d.length;
      break;
    case AttackStyle::Buffet:
      // Rears up with its wings spread, neck out, and beats forward with them.
      bodyRear += -0.5f * cock - 0.25f * hit;
      wingSpread = std::max(wingSpread, std::max(cock, hit));
      wingBeat += 0.4f * cock - 0.7f * hit + 0.3f * std::sin(time * 18) * hit;
      neckAdd += 0.3f * cock + 0.5f * hit;
      headAdd += -0.2f * cock;
      lunge += 0.1f * hit * d.length;
      break;
  }
  // Birds in the air and on the water: legs tucked up, or under the water; a waddle rocks the body.
  if (bird) {
    lift -= rig.legLength * 0.9f * st.swim;
    lunge += 0.0f;
    for (int i = 0; i < 4; ++i) legAdd[i] += 1.25f * st.fly + 0.4f * st.swim;
    if (d.has(life::kDabble) && st.swim > 0.5f) bodyRear += 1.1f * st.graze * st.swim;  // tail up, head under
    neckAdd += 0.7f * st.fly;
    headAdd += -0.5f * st.fly;
  }

  Matrix root = MatrixTranslate(0, lift, lunge);
  if (st.dead > 0.01f) {
    const float roll = (scuttle ? kPi : kPi * 0.5f) * st.dead;
    const float up = (scuttle ? rig.legLength * 0.8f : rig.bodyWidth * 0.5f - rig.legLength * 0.3f) * st.dead;
    root = MatrixMultiply(MatrixMultiply(MatrixRotateZ(roll), MatrixTranslate(0, up, 0)), MatrixTranslate(0, lift * (1 - st.dead), 0));
  }
  const Vector3 at = r.rel(c.pos);  // relative to the renderer's origin
  root = MatrixMultiply(MatrixMultiply(MatrixMultiply(root, MatrixScale(c.scale, c.scale, c.scale)), MatrixRotateY(c.yaw)),
                        MatrixTranslate(at.x, at.y, at.z));

  auto colourOf = [&](Color base) {
    Color col = tint > 0 ? mix(base, tintColor, tint) : base;
    col.a = 255;
    return col;
  };

  if (distance > 45 && !rig.far.empty()) {
    for (const Piece& p : rig.far)
      if (p.mesh >= 0 && !(p.wool && c.shorn)) r.drawMesh(meshes_[std::size_t(p.mesh)], root, colourOf(p.color), 0.12f);
    return;
  }

  const bool hasNeck = std::any_of(rig.parts.begin(), rig.parts.end(), [](const Part& p) { return p.role == Role::Neck; });
  const float live = 1 - st.dead;
  bodyRear *= live;
  bodyFront *= live;
  bodyRock *= live;
  std::vector<Matrix> world(rig.parts.size());
  std::vector<float> shin(rig.parts.size(), 0.0f);  // by leg part: how far its lower leg bends
  for (std::size_t i = 0; i < rig.parts.size(); ++i) {
    const Part& p = rig.parts[i];
    float pitch = 0, yaw = 0, roll = 0;
    switch (p.role) {
      case Role::Body:
        break;
      case Role::Leg: {
        const int li = legIndex(p);
        // A gallop's leg order: front left, front right, hind left, hind right a little after each other.
        const float gallopPhase[4] = {0.0f, 0.12f, 0.55f, 0.67f};
        const float phase = p.swingY ? p.phase : p.phase + (gallopPhase[li] - p.phase) * gallop;
        const float ph = g + phase * 2 * kPi;
        float bend = 0;
        if (p.swingY) {
          yaw = std::sin(ph) * amp * 0.8f * float(p.side);
          roll = std::max(0.0f, std::cos(ph)) * 0.25f * amp * float(p.side);
        } else if (hop) {
          pitch = std::sin(p.front ? g : g + kPi) * amp * 0.9f;
        } else {
          pitch = std::sin(ph) * amp * (1 + 0.15f * gallop);
          // The knee bends as the foot swings forward, so the foot lifts clear instead of scraping along.
          bend = std::max(0.0f, -std::cos(ph)) * (0.35f + 1.5f * amp) * (p.front ? 1.0f : -1.0f);
        }
        // Folded under to rest.
        if (!p.swingY) {
          const float fold = rig.knees ? 1.2f : 1.4f;
          pitch = pitch * (1 - st.rest) + (p.front ? -fold : fold) * st.rest;
          bend = bend * (1 - st.rest) + (rig.knees ? (p.front ? 2.8f : -2.8f) : 0.0f) * st.rest;
        }
        // The body tips: legs on the pivot stay planted, the others lift with it.
        if (!p.front) pitch -= bodyRear;
        else {
          pitch -= bodyFront;
          pitch += bodyRear * 0.4f;
          if (d.has(life::kRear)) bend += -bodyRear * 0.8f;  // a rearing bear's paws curl
        }
        pitch -= bodyRock;
        pitch += legAdd[li];
        roll += legRoll[li];
        bend += shinAdd[li];
        if (m == Mode::Warn && d.has(life::kCharge) && p.front && p.side > 0) {  // pawing the ground
          const float paw = std::max(0.0f, std::sin(time * 9));
          pitch -= 0.6f * paw;
          bend += 0.9f * paw;
        }
        pitch *= live;
        yaw *= live;
        roll *= live;
        shin[i] = bend * live;
        break;
      }
      case Role::Shin:
        if (p.parent >= 0) pitch = shin[std::size_t(p.parent)];
        break;
      case Role::Neck:
        pitch = 0.95f * st.graze - 0.3f * st.browse - 0.15f * st.alert + 0.05f * std::sin(g * 2) * amp;
        pitch += 0.4f * st.rest + neckAdd;
        pitch -= bodyFront * 0.5f;
        pitch *= live;
        break;
      case Role::Head:
        if (hasNeck) pitch = 0.25f * st.graze - 0.25f * st.browse;
        else pitch = 0.6f * st.graze - 0.35f * st.browse + 0.05f * std::sin(g * 2) * amp;
        pitch += 0.08f * std::sin(time * 8 + idf) * st.graze;              // chewing
        pitch += 0.35f * st.rest * (m == Mode::Sleep ? 1.0f : 0.4f) - 0.2f * st.alert;
        pitch += headAdd;
        if (style == AttackStyle::Sting) pitch += 0.3f * hit;
        if (m == Mode::Warn && d.has(life::kRoar)) pitch -= 0.45f;
        if (m == Mode::Warn && d.has(life::kCharge)) pitch += 0.35f;
        // Looking about while idle.
        if (m == Mode::Idle || m == Mode::Rest) yaw = 0.35f * std::sin(time * 0.45f + idf);
        yaw += headYaw;
        pitch *= live;
        yaw *= live;
        break;
      case Role::Tail:
        yaw = std::sin(time * (2.2f + amp * 4) + idf) * (0.22f + amp * 0.3f) * live;
        if (m == Mode::Flee && !bird) pitch = -0.7f;  // a white flag going up
        pitch += tailAdd - 0.25f * gallop;
        if (bird) {
          yaw *= 0.3f;
          pitch += 1.25f * st.fan + 0.15f * std::sin(time * 0.7f + idf) * st.fan;  // fanned up and quivering
          pitch -= 0.3f * st.fly;
        }
        pitch *= live;
        break;
      case Role::Wing:
        // Folded along the body; swung out sideways at the shoulder to spread, and rolled up and down to beat.
        yaw = -float(p.side) * 1.5f * wingSpread * live;
        roll = float(p.side) * wingBeat * live;
        break;
      case Role::Trunk:
        pitch = 0.12f * std::sin(time * 1.3f + idf) - 0.7f * st.browse - 0.3f * st.graze;
        if (d.has(life::kTrumpet)) pitch -= 2.1f * st.warn;
        pitch += trunkAdd + 0.15f * std::sin(g * 2) * amp;
        pitch *= live;
        break;
      case Role::Ear:
        yaw = float(p.side) * (0.08f + 0.1f * std::sin(time * 1.6f + idf) + 0.85f * st.warn + earAdd) * live;
        break;
      case Role::Claw:
        yaw = float(p.side) * 0.22f * std::sin(time * 9 + idf) * ((m == Mode::Chase || m == Mode::Attack) ? 1.0f : 0.15f);
        yaw += float(p.side) * 0.35f * cock;  // pincers open as the sting draws back
        pitch = -0.3f * cock - 0.4f * hit;
        yaw *= live;
        break;
      case Role::Stinger:
        pitch = (0.06f * std::sin(time * 2 + idf) - 0.35f * cock + 1.15f * hit) * live;
        break;
      case Role::Decor:
        break;
    }
    Matrix local = about(p.pivot, pitch, yaw, roll);
    if (p.role == Role::Body) {
      local = about(p.pivot, bodyRock, 0, bodyRoll);
      if (bodyFront != 0) local = MatrixMultiply(local, about(rig.frontHip, bodyFront, 0));
      if (bodyRear != 0) local = MatrixMultiply(local, about(p.hasRear ? p.rear : rig.hindHip, bodyRear, 0));
    }
    world[i] = MatrixMultiply(local, p.parent >= 0 ? world[std::size_t(p.parent)] : root);
    if ((p.leaderOnly && !c.leader) || (p.maleOnly && c.female) || (p.femaleOnly && !c.female)) continue;
    for (const Piece& pc : p.pieces)
      if (pc.mesh >= 0 && !(pc.wool && c.shorn)) r.drawMesh(meshes_[std::size_t(pc.mesh)], world[i], colourOf(pc.color), 0.12f);
  }
}

}  // namespace pb
