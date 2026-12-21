#include "game/SurvivalGame.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "app/Paths.hpp"
#include "app/SettingsWindow.hpp"
#include "core/util/Utf8Path.hpp"
#include "imgui.h"
#include "rlImGui.hpp"

using namespace foundry::compat;

namespace pb {

using survival::ItemIndex;
using survival::ProcessIndex;
using survival::Result;
using survival::SurvivalWorld;
using world::CellPos;

namespace {

double nowMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr double kCellM = world::kCellM;
constexpr double kHalfW = Walker::kHalfWidth, kHeight = Walker::kHeight;
static_assert(Walker::kHalfWidth * 2 - SurvivalWorld::kPlayerWidth < 1e-6 && SurvivalWorld::kPlayerWidth - Walker::kHalfWidth * 2 < 1e-6 &&
              Walker::kHeight - SurvivalWorld::kPlayerHeight < 1e-6 && SurvivalWorld::kPlayerHeight - Walker::kHeight < 1e-6);
constexpr double kChunkM = world::kChunkCells * world::kCellM;

ImVec4 col4(std::uint8_t r, std::uint8_t g, std::uint8_t b, float a = 1) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a); }

float smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
Vector3 lerp3(Vector3 a, Vector3 b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }
Color lerpC(Color a, Color b, float t) {
  auto l = [t](unsigned char x, unsigned char y) { return (unsigned char)std::lround(x + (y - x) * t); };
  return {l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), 255};
}

bool rayAabb(DVec3 o, DVec3 d, DVec3 lo, DVec3 hi, double& t) {
  double t0 = 0, t1 = 1e300;
  const double O[3] = {o.x, o.y, o.z}, D[3] = {d.x, d.y, d.z}, L[3] = {lo.x, lo.y, lo.z}, H[3] = {hi.x, hi.y, hi.z};
  for (int k = 0; k < 3; ++k) {
    if (std::abs(D[k]) < 1e-12) {
      if (O[k] < L[k] || O[k] > H[k]) return false;
      continue;
    }
    double a = (L[k] - O[k]) / D[k], b = (H[k] - O[k]) / D[k];
    if (a > b) std::swap(a, b);
    t0 = std::max(t0, a);
    t1 = std::min(t1, b);
    if (t0 > t1) return false;
  }
  t = t0;
  return true;
}

IVec3 dirVec(Dir d) {
  switch (d) {
    case Dir::PosX: return {1, 0, 0};
    case Dir::NegX: return {-1, 0, 0};
    case Dir::PosY: return {0, 1, 0};
    case Dir::NegY: return {0, -1, 0};
    case Dir::PosZ: return {0, 0, 1};
    default: return {0, 0, -1};
  }
}

std::string lowerFirst(std::string s) {
  if (!s.empty() && s[0] >= 'A' && s[0] <= 'Z') s[0] = char(s[0] - 'A' + 'a');
  return s;
}

// "Bear" -> "You were killed by a bear."
std::string killedText(const std::string& by) {
  if (by.empty()) return {};
  if (by == "venom") return "Venom killed you.";
  if (by == "an animal") return "You were killed by an animal.";
  const std::string n = lowerFirst(by);
  const bool vowel = std::string("aeiou").find(n[0]) != std::string::npos;
  return std::string("You were killed by ") + (vowel ? "an " : "a ") + n + ".";
}

std::string clock(float tod) {
  const int mins = int(tod * 24 * 60) % (24 * 60);
  char b[16];
  std::snprintf(b, sizeof b, "%02d:%02d", mins / 60, mins % 60);
  return b;
}

}  // namespace

SurvivalGame::SurvivalGame(const survival::Rules& rules, const world::FeatureLibrary& features, BrickRenderer& renderer,
                           Settings& settings, Updater& updater, SurvivalPaths paths,
                           std::unique_ptr<SurvivalWorld> world)
    : rules_(rules),
      features_(features),
      r_(renderer),
      settings_(settings),
      updater_(updater),
      paths_(std::move(paths)),
      world_(std::move(world)),
      pc_(settings) {
  terrain_.init(world_->terrain());
  if (!water_.init(world_->terrain(), world_->gen().settings().seed)) std::fprintf(stderr, "the water shader failed to load\n");
  std::string err;
  nature_.init(features_, rules_, paths_.gameRoot, err);
  if (!err.empty()) std::fprintf(stderr, "nature models: %s\n", err.c_str());
  if (const life::Ecosystem* eco = world_->life()) {
    std::string cerr;
    creatures_.init(eco->species(), paths_.gameRoot, cerr);
    if (!cerr.empty()) std::fprintf(stderr, "creature models: %s\n", cerr.c_str());
  }
  {
    std::string herr;
    held3d_.init(paths_.gameRoot, herr);
    if (!herr.empty()) std::fprintf(stderr, "held models: %s\n", herr.c_str());
  }
  {
    std::string serr;
    sky_.init(paths_.gameRoot, serr);
    if (!serr.empty()) std::fprintf(stderr, "sky models: %s\n", serr.c_str());
  }
  walk_.yaw = world_->player().yaw;
  walk_.pitch = world_->player().pitch;
  say("Welcome to " + world_->info().name + ". Press F1 for controls.");
}

SurvivalGame::~SurvivalGame() { shutdown(); }

void SurvivalGame::shutdown() {
  if (shutDown_) return;
  shutDown_ = true;
  save();
  terrain_.shutdown();
  water_.shutdown();
  nature_.shutdown();
  if (scaled_.id) UnloadRenderTexture(scaled_);
  scaled_ = {};
  creatures_.shutdown();
  held3d_.shutdown();
  sky_.shutdown();
  stars_ = nullptr;
  effects_.clear();
  for (auto& [id, lid] : lids_)
    if (lid.has) UnloadMesh(lid.mesh);
  lids_.clear();
  if (IsCursorHidden()) EnableCursor();
}

bool SurvivalGame::save(std::string* error) {
  world_->player().yaw = walk_.yaw;
  world_->player().pitch = walk_.pitch;
  std::string err;
  const bool ok = world_->save(paths_.worldDir, err);
  if (!ok) say("Couldn't save the world: " + err, true);
  if (error) *error = err;
  return ok;
}

void SurvivalGame::setTimeOfDay(float t) {
  const double day = std::floor(world_->time() / world_->daySeconds());
  world_->setTime((day + t) * world_->daySeconds());
}

void SurvivalGame::say(std::string s, bool bad) {
  if (s.empty()) return;
  messages_.push_back({std::move(s), 0, bad});
  while (messages_.size() > 6) messages_.pop_front();
}

// ---- Camera ------------------------------------------------------------------------------------------------------------

DVec3 SurvivalGame::eye() const {
  const DVec3& p = world_->player().pos;
  Walker w = walk_;
  w.pos = p;
  return w.eye(settings_.headBob);
}

DVec3 SurvivalGame::forward() const {
  return walk_.forward();
}

void SurvivalGame::placeOrigin() {
  // Everything is drawn relative to the corner of the chunk the eye is in, so what's near stays small and precise in
  // floats, however far from the world's middle you've walked. Nothing drawn keeps positions relative to it from one
  // frame to the next, so it can move whenever the eye crosses into another chunk.
  const DVec3 e = eye();
  const std::int64_t step = world::kChunkCells * kTicksPerStud;
  r_.setOrigin(std::int64_t(std::floor(e.x / kChunkM)) * step, std::int64_t(std::floor(e.z / kChunkM)) * step);
}

Camera3D SurvivalGame::camera() const {
  const DVec3 e = eye(), f = forward();
  Camera3D c{};
  c.position = r_.rel(e);
  c.target = {c.position.x + float(f.x), c.position.y + float(f.y), c.position.z + float(f.z)};
  c.up = {0, 1, 0};
  c.fovy = settings_.fov;
  c.projection = CAMERA_PERSPECTIVE;
  return c;
}

// ---- Physics -----------------------------------------------------------------------------------------------------------

// Inside a vessel's hull the sea doesn't reach you, though you're below its level.
bool SurvivalGame::inWater(DVec3 p) const { return world_->waterAt(p) && !world_->vesselUnder(p, 3.0); }

bool SurvivalGame::solidBox(DVec3 lo, DVec3 hi, double* topOut) const {
  bool hit = false;
  double top = -1e9;
  auto note = [&](double t) {
    hit = true;
    top = std::max(top, t);
  };
  const world::Terrain& t = world_->terrain();
  const std::int64_t x0 = std::int64_t(std::floor(lo.x / kCellM)), x1 = std::int64_t(std::floor((hi.x - 1e-6) / kCellM));
  const std::int64_t y0 = std::int64_t(std::floor(lo.y / kPlateM)), y1 = std::int64_t(std::floor((hi.y - 1e-6) / kPlateM));
  const std::int64_t z0 = std::int64_t(std::floor(lo.z / kCellM)), z1 = std::int64_t(std::floor((hi.z - 1e-6) / kCellM));
  for (std::int64_t x = x0; x <= x1; ++x)
    for (std::int64_t z = z0; z <= z1; ++z)
      for (std::int64_t y = y0; y <= y1; ++y)
        if (t.solid(x, y, z)) note((y + 1) * kPlateM);
  // Parts and stations, as boxes in ticks.
  const TickBox box{{std::int64_t(std::floor(lo.x / kTickM)), std::int64_t(std::floor(lo.y / kTickM)), std::int64_t(std::floor(lo.z / kTickM))},
                    {std::int64_t(std::ceil(hi.x / kTickM)), std::int64_t(std::ceil(hi.y / kTickM)), std::int64_t(std::ceil(hi.z / kTickM))}};
  auto overlaps = [](const TickBox& a, const TickBox& b) {
    return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z && b.min.z < a.max.z;
  };
  for (const PartInstance& p : world_->scene().parts()) {
    const TickBox b = world_->scene().worldBounds(p);
    if (overlaps(b, box)) note(b.max.y * kTickM);
  }
  for (const survival::Station& s : world_->stations()) {
    if (s.vessel) continue;  // aboard a vessel: with its hull, below
    CellPos slo, shi;
    world_->stationBox(s.def, s.cell, s.rot, slo, shi);
    const TickBox b{{slo.x * kTicksPerStud, slo.y * kTicksPerPlate, slo.z * kTicksPerStud},
                    {shi.x * kTicksPerStud, shi.y * kTicksPerPlate, shi.z * kTicksPerStud}};
    if (overlaps(b, box)) note(b.max.y * kTickM);
  }
  // Tree trunks and rocks (features with a solid radius).
  const std::int64_t cx = std::int64_t(std::floor(lo.x / kChunkM)), cz = std::int64_t(std::floor(lo.z / kChunkM));
  for (std::int64_t dx = -1; dx <= 1; ++dx)
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
      auto it = featureCache_.find(world::chunkKey(cx + dx, cz + dz));
      if (it == featureCache_.end()) continue;
      for (const world::Feature& f : it->second) {
        const world::FeatureDef& d = features_.def(f.def);
        if (d.radius <= 0) continue;
        const double r = d.radius * f.scale * (d.height < 2.0f ? 0.8 : 1.0);
        const double h = d.height < 2.0f ? d.height * f.scale : 3.0;  // trunks: you walk under the leaves
        if (f.x + r > lo.x && f.x - r < hi.x && f.z + r > lo.z && f.z - r < hi.z && f.y + h > lo.y && f.y < hi.y)
          note(f.y + h);
      }
    }
  // Vessels' hulls and what stands on their decks.
  double vt = 0;
  if (world_->vesselSolid(lo, hi, &vt)) note(vt);
  if (topOut) *topOut = top;
  return hit;
}

void SurvivalGame::updateLook(float) {
  if (noInput_) return;
  const Vector2 d = GetMouseDelta();
  walk_.look(d.x, d.y, settings_.mouseSensitivity, settings_.invertY);
}

void SurvivalGame::updateMovement(float dt) {
  survival::Player& pl = world_->player();
  DVec3& p = pl.pos;
  if (world_->helm()) return updateHelm(dt);
  const bool input = !noInput_ && !paused_ && !showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !bindingInProgress();
  if (buildMode_) pc_.setGroups({ActionGroup::OnFoot, ActionGroup::Building});
  else pc_.setGroups({ActionGroup::OnFoot});
  WalkInput in;
  if (input) in = pc_.walk();
  else pc_.resetToggles();
  if (scriptWalk_) in.forward = 1;
  if (scriptSprint_) in.sprint = true;
  walk_.canSprint = pl.needs.stamina > 1 && !pl.blocking;
  walk_.speedScale = world_->speedScale();
  walk_.pos = p;
  // The water here: the swell lifts and drops a swimmer, and rivers carry them downstream. Not in a boat.
  {
    const world::WaterPoint w = world::waterPoint(world_->terrain(), p.x, p.z);
    const bool afloat = aboard_ != 0;
    walk_.waterSurface = w.water && !afloat ? water_.waves().height(p.x, p.z, world_->time(), w.scale) - 0.03 : std::nan("");
    walk_.drift = afloat ? DVec3{} : DVec3{w.flowX, 0, w.flowZ};
  }
  const bool jumped = walk_.step(in, dt, [this](DVec3 lo, DVec3 hi, double* top) { return solidBox(lo, hi, top); },
                                 [this](DVec3 q) { return inWater(q); });
  p = walk_.pos;
  if (jumped) pl.needs.stamina = std::max(0.0f, pl.needs.stamina - 2.0f);
  // On (or in) a vessel: it carries you along (update()).
  aboard_ = world_->vesselUnder(p, walk_.grounded ? 0.4 : 2.5);
  // Stay inside the world: a finite one is ringed by ocean anyway; an infinite one has a border 50,000 km out.
  const double lim = world_->gen().halfCells() * kCellM;
  p.x = std::clamp(p.x, -lim, lim);
  p.z = std::clamp(p.z, -lim, lim);
  if (p.y < -60) {  // fell through somewhere impossible: put back on top
    const std::int64_t x = std::int64_t(std::floor(p.x / kCellM)), z = std::int64_t(std::floor(p.z / kCellM));
    p.y = world_->terrain().surfaceY(x, z) * kPlateM + 0.1;
    walk_.vel = {};
  }
}

// ---- Features near the player ------------------------------------------------------------------------------------------

float SurvivalGame::natureDistance() const { return std::min(settings_.terrainDistance, 240.0f); }

void SurvivalGame::updateFeatures() {
  const DVec3& p = world_->player().pos;
  const std::int64_t ccx = std::int64_t(std::floor(p.x / kChunkM)), ccz = std::int64_t(std::floor(p.z / kChunkM));
  const int R = int(std::ceil(natureDistance() / kChunkM));
  // Re-read the ring around the player now and then: harvested things grow back.
  featureRefresh_ += frameTime_;
  if (featureRefresh_ > 5) {
    featureRefresh_ = 0;
    for (std::int64_t dx = -2; dx <= 2; ++dx)
      for (std::int64_t dz = -2; dz <= 2; ++dz) featureCache_.erase(world::chunkKey(ccx + dx, ccz + dz));
  }
  // Fill in missing chunks, nearest first, within a slice of the frame (a chunk takes a fifth of a millisecond or so).
  const double until = nowMs() + (loading_ ? 40.0 : 1.5);
  bool more = true;
  for (int r = 0; r <= R && more; ++r)
    for (std::int64_t dx = -r; dx <= r && more; ++dx)
      for (std::int64_t dz = -r; dz <= r && more; ++dz) {
        if (std::max(std::llabs(dx), std::llabs(dz)) != r) continue;
        const std::uint64_t key = world::chunkKey(ccx + dx, ccz + dz);
        if (featureCache_.count(key)) continue;
        std::vector<world::Feature> fs;
        world_->standingFeatures(ccx + dx, ccz + dz, fs);
        featureCache_[key] = std::move(fs);
        more = nowMs() < until;
      }
  for (auto it = featureCache_.begin(); it != featureCache_.end();) {
    const std::int64_t cx = std::int32_t(std::uint32_t(it->first >> 32)), cz = std::int32_t(std::uint32_t(it->first));
    if (std::llabs(cx - ccx) > R + 2 || std::llabs(cz - ccz) > R + 2) it = featureCache_.erase(it);
    else ++it;
  }
  // A new day: the leaves and fruit of what's already loaded catch up, a few chunks a frame, nearest last (so the
  // ones about you change first: the queue is taken from the back).
  const int today = world_->calendar().day;
  if (today != lookDay_) {
    lookDay_ = today;
    lookQueue_.clear();
    for (auto& [key, list] : featureCache_) lookQueue_.push_back(key);
    std::sort(lookQueue_.begin(), lookQueue_.end(), [&](std::uint64_t a, std::uint64_t b) {
      auto d = [&](std::uint64_t k) {
        const std::int64_t cx = std::int32_t(std::uint32_t(k >> 32)), cz = std::int32_t(std::uint32_t(k));
        return std::max(std::llabs(cx - ccx), std::llabs(cz - ccz));
      };
      return d(a) > d(b);
    });
  }
  for (int n = 0; n < 16 && !lookQueue_.empty(); ++n) {
    auto it = featureCache_.find(lookQueue_.back());
    lookQueue_.pop_back();
    if (it != featureCache_.end())
      for (world::Feature& f : it->second) world_->seasonLook(f);
  }
}

// ---- Aim ---------------------------------------------------------------------------------------------------------------

void SurvivalGame::updateTarget() {
  target_ = {};
  const DVec3 o = eye(), d = forward();
  const double reach = SurvivalWorld::kReach;
  double best = reach;

  // Terrain.
  {
    double t;
    Dir face;
    CellPos c;
    if (world_->terrain().raycastCell({o.x / kTickM, o.y / kTickM, o.z / kTickM}, d, reach / kTickM, t, face, c) &&
        t * kTickM < best) {
      best = t * kTickM;
      target_.kind = TargetKind::Terrain;
      target_.cell = c;
      target_.face = face;
    }
  }
  // Parts.
  {
    RayHit hit;
    if (world_->scene().raycast({o.x / kTickM, o.y / kTickM, o.z / kTickM}, d, hit, {}, best / kTickM) && hit.part != kGround &&
        hit.t * kTickM < best) {
      best = hit.t * kTickM;
      target_.kind = TargetKind::Part;
      target_.part = hit.part;
      target_.face = hit.face;
    }
  }
  // Vessels' parts.
  {
    std::uint32_t vid = 0;
    RayHit hit;
    if (world_->raycastVessel(o, d, best, vid, hit) && hit.t < best) {
      best = hit.t;
      target_.kind = TargetKind::VesselPart;
      target_.vessel = vid;
      target_.part = hit.part;
      target_.face = hit.face;
      target_.local = hit.point;
    }
  }
  // Stations.
  {
    std::uint32_t id;
    double t;
    if (world_->raycastStation(o, d, reach, id, t) && t < best) {
      best = t;
      target_.kind = TargetKind::Station;
      target_.station = id;
    }
  }
  // Features (as boxes).
  const std::int64_t cx = std::int64_t(std::floor(o.x / kChunkM)), cz = std::int64_t(std::floor(o.z / kChunkM));
  for (std::int64_t dx = -1; dx <= 1; ++dx)
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
      auto it = featureCache_.find(world::chunkKey(cx + dx, cz + dz));
      if (it == featureCache_.end()) continue;
      for (const world::Feature& f : it->second) {
        const world::FeatureDef& def = features_.def(f.def);
        const double r = std::max(0.3, double(def.radius)) * f.scale * (def.height > 2 ? 1.0 : 1.2);
        const double h = std::max(0.25, double(def.height) * f.scale);
        double t;
        if (rayAabb(o, d, {f.x - r, f.y, f.z - r}, {f.x + r, f.y + h, f.z + r}, t) && t < best) {
          best = t;
          target_.kind = TargetKind::Feature;
          target_.feature = f;
        }
      }
    }
  // Animals, alive or dead.
  if (const life::Ecosystem* eco = world_->life()) {
    std::uint32_t id = 0;
    double t = 0;
    if (eco->raycast(o, d, best, true, id, t) && t < best) {
      const life::Creature* c = eco->find(id);
      best = t;
      target_.kind = c && c->alive() ? TargetKind::Creature : TargetKind::Carcass;
      target_.creature = id;
    }
  }
  // Spent arrows, darts and javelins: picked out generously, since they are thin.
  {
    double t = 0;
    if (const std::uint32_t id = world_->raycastProjectile(o, d, std::min(best + 0.3, reach), t)) {
      best = std::min(best, t);
      target_.kind = TargetKind::Spent;
      target_.spent = id;
    }
  }
  // Water, if nothing solid is nearer.
  for (double t = 0.2; t < best; t += 0.15) {
    const DVec3 q{o.x + d.x * t, o.y + d.y * t, o.z + d.z * t};
    if (inWater(q)) {
      best = t;
      target_.kind = TargetKind::Water;
      break;
    }
  }
  target_.distance = best;
  target_.point = {o.x + d.x * best, o.y + d.y * best, o.z + d.z * best};
}

void SurvivalGame::selectPart(PartIndex p, MaterialIndex m) {
  buildPart_ = p;
  buildMaterial_ = m;
  held_ = {};
  if (p == kNoPart) return;
  PartInstance pi;
  pi.def = p;
  pi.material = m;
  held_.parts.push_back(pi);
  held_.normalize(rules_.parts());
}

bool SurvivalGame::stationGhost(CellPos& cell) const {
  const survival::Player& pl = world_->player();
  const survival::ItemStack& s = pl.inv.slots[std::size_t(pl.hotbar)];
  if (s.empty() || rules_.item(s.item).placesStation == survival::kHand) return false;
  if (target_.kind != TargetKind::Terrain || target_.face != Dir::PosY) return false;
  CellPos lo, hi;
  world_->stationBox(rules_.item(s.item).placesStation, {0, 0, 0}, stationRot_, lo, hi);
  // Centre the footprint on the aimed cell, standing on its top.
  cell = {target_.cell.x - hi.x / 2, target_.cell.y + 1, target_.cell.z - hi.z / 2};
  return true;
}

void SurvivalGame::updateActions(float dt) {
  survival::Player& pl = world_->player();
  const bool input = !noInput_ && !paused_ && !showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !pl.dead &&
                     !bindingInProgress();
  targetText_.clear();
  targetWhy_.clear();
  targetHint_.clear();
  digArea_.clear();
  targetColour_ = IM_COL32(255, 255, 255, 235);

  // Hotbar.
  if (input) {
    for (int i = 0; i < survival::Inventory::kHotbar; ++i)
      if (pc_.pressed(Act(int(Act::Slot1) + i))) pl.hotbar = i;
    constexpr int n = survival::Inventory::kHotbar;
    if (pc_.pressed(Act::NextItem)) pl.hotbar = (pl.hotbar + 1) % n;
    if (pc_.pressed(Act::PrevItem)) pl.hotbar = (pl.hotbar + n - 1) % n;
    if (pc_.pressed(Act::BuildMode)) {
      buildMode_ = !buildMode_;
      if (buildMode_ && buildPart_ == kNoPart && !pl.inv.parts.empty())
        selectPart(pl.inv.parts.begin()->first.first, pl.inv.parts.begin()->first.second);
      const Bindings& b = settings_.controls;
      say(buildMode_ ? "Building: " + actionKeys(b, Act::PlacePart) + " places, " + actionKeys(b, Act::TurnPart) + " turns, " +
                           actionKeys(b, Act::TipPart) + " tips, " + actionKeys(b, Act::Inventory) + " picks a part"
                     : "Building off");
    }
    if (buildMode_ && !held_.empty()) {
      if (pc_.pressed(Act::TurnPart)) held_.turn(Orientation::yaw(1));
      if (pc_.pressed(Act::TurnPartBack)) held_.turn(Orientation::yaw(3));
      if (pc_.pressed(Act::TipPart)) held_.turn(Orientation::about(Axis::X, 1));
      if (pc_.pressed(Act::TipPartSide)) held_.turn(Orientation::about(Axis::Z, 1));
    }
    if (pc_.pressed(Act::TurnStation)) stationRot_ = (stationRot_ + 1) & 3;
  }

  // Describe what's aimed at.
  float seconds = 0;
  Result can;
  std::string key;
  switch (target_.kind) {
    case TargetKind::Feature: {
      const world::FeatureDef& d = features_.def(target_.feature.def);
      can = world_->canHarvest(target_.feature.id, &seconds);
      targetText_ = d.name;
      key = "f" + std::to_string(target_.feature.id);
      if (const survival::Plot* plot = world_->plotOfFeature(target_.feature.id)) {
        targetText_ = world_->plotText(*plot);
        const survival::ItemStack& h = pl.inv.slots[std::size_t(pl.hotbar)];
        if (!h.empty() && rules_.item(h.item).id == "pb:pot_of_water" && !plot->nearWater)
          targetHint_ = actionKeys(settings_.controls, Act::UseItem) + ": water it";
        else if (!h.empty() && rules_.item(h.item).id == "pb:compost" && plot->fertility < 99.5f)
          targetHint_ = actionKeys(settings_.controls, Act::UseItem) + ": feed the earth";
        else if (!plot->dead && !plot->ripe() && plot->water <= 0 && !plot->nearWater)
          targetHint_ = plot->perennial && plot->grown() ? "Dry: it sets no fruit until it's watered" : "Dry: water it with a pot of water";
        else if (plot->perennial && plot->grown() && !plot->fruit && pl.inv.bestTool("hoe") >= 0)
          targetHint_ = "A hoe grubs it up";
      }
      break;
    }
    case TargetKind::Terrain: {
      const world::Mat m = world_->terrain().cell(target_.cell.x, target_.cell.y, target_.cell.z);
      targetText_ = world::matInfo(m).name;
      const survival::ItemStack& h = pl.inv.slots[std::size_t(pl.hotbar)];
      const survival::Plot* plot = world_->plotAt(target_.cell);
      if (plot) targetText_ = world_->plotText(*plot);
      const std::string cellKey = std::to_string(target_.cell.x) + "," + std::to_string(target_.cell.y) + "," + std::to_string(target_.cell.z);
      // A hoe in hand over earth tills a plot; elsewhere a tool breaks a patch across the face (sneaking, one stud).
      tilling_ = !h.empty() && rules_.item(h.item).isTool && rules_.item(h.item).tool.kind == "hoe" && SurvivalWorld::tillable(m);
      if (tilling_) {
        can = world_->canTill(target_.cell, &seconds);
        constexpr int span = SurvivalWorld::kPlotSpan;
        const std::int64_t px = floorDiv(target_.cell.x, span) * span, pz = floorDiv(target_.cell.z, span) * span;
        digArea_.push_back(target_.cell);
        for (int dx = 0; dx < span; ++dx)
          for (int dz = 0; dz < span; ++dz)
            if (px + dx != target_.cell.x || pz + dz != target_.cell.z) digArea_.push_back({px + dx, target_.cell.y, pz + dz});
        key = "h" + cellKey;
        if (can.ok) targetHint_ = actionKeys(settings_.controls, Act::Work) + ": " + lowerFirst(can.message);
      } else {
        const bool one = walk_.sneaking;
        can = world_->canDig(target_.cell, target_.face, one, &seconds, &digArea_);
        if (digArea_.size() > 1) {
          targetText_ += "  (" + std::to_string(digArea_.size()) + " studs)";
          targetHint_ = actionKeys(settings_.controls, Act::Sneak) + ": dig a single stud";
        }
        key = "t" + cellKey + "/" + std::to_string(int(target_.face)) + (one ? "s" : "");
      }
      if (plot) {
        const std::string use = actionKeys(settings_.controls, Act::UseItem);
        const survival::CropIndex ci = h.empty() ? survival::kNoCrop : rules_.cropForSeed(h.item);
        if (ci != survival::kNoCrop && plot->bare()) targetHint_ = use + (rules_.crop(ci).perennial ? ": plant " : ": sow ") + lowerFirst(rules_.crop(ci).name);
        else if (!h.empty() && rules_.item(h.item).id == "pb:pot_of_water" && !plot->nearWater) targetHint_ = use + ": water it";
        else if (!h.empty() && rules_.item(h.item).id == "pb:compost" && plot->fertility < 99.5f) targetHint_ = use + ": feed the earth";
        else if (plot->bare()) targetHint_ = "Hold seeds (or a sapling) and press " + use + " to sow; a pot of water wets it; compost feeds it";
      }
      break;
    }
    case TargetKind::Part: {
      if (const PartInstance* p = world_->scene().find(target_.part)) {
        targetText_ = rules_.parts().part(p->def).name + " (" + rules_.parts().material(p->material).name + ")";
        can = Result::yes();
        seconds = 0.4f;
        key = "p" + std::to_string(target_.part);
        // A rudder on a hull at the water's edge: launch it.
        if (rules_.parts().part(p->def).function.kind == "rudder") {
          const Result l = world_->canLaunch(target_.part);
          if (l.ok) targetHint_ = actionKeys(settings_.controls, Act::Interact) + ": launch the boat";
          else if (!l.message.empty()) targetHint_ = "To launch: " + lowerFirst(l.message);
        }
      }
      break;
    }
    case TargetKind::VesselPart: {
      const survival::Vessel* v = world_->vessel(target_.vessel);
      const PartInstance* p = v ? v->scene().find(target_.part) : nullptr;
      if (!p) break;
      targetText_ = rules_.parts().part(p->def).name + " (" + rules_.parts().material(p->material).name + ")";
      can = Result::yes();
      seconds = 0.4f;
      key = "v" + std::to_string(target_.vessel) + ":" + std::to_string(target_.part);
      const std::string fn = rules_.parts().part(p->def).function.kind;
      const std::string e = actionKeys(settings_.controls, Act::Interact);
      if (v->capsized()) targetHint_ = e + ": heave the boat upright";
      else if (fn == "rudder") targetHint_ = e + ": take the helm";
      else if (fn == "anchor") targetHint_ = e + (v->anchored ? ": raise the anchor" : ": drop the anchor");
      break;
    }
    case TargetKind::Station:
      if (const survival::Station* s = world_->station(target_.station)) {
        targetText_ = rules_.station(s->def).name + "  [E] use";
        std::string why;
        if (!world_->stationWorking(*s, &why)) targetText_ += "  (" + why + ")";
      }
      break;
    case TargetKind::Water: targetText_ = "Water  [E] drink"; break;
    case TargetKind::Spent:
      for (const survival::Projectile& p : world_->projectiles())
        if (p.id == target_.spent)
          targetText_ = rules_.item(p.ammo).name + "  [" + actionKeys(settings_.controls, Act::Interact) + "] pick up";
      break;
    case TargetKind::Creature:
      if (const life::Creature* c = world_->life()->find(target_.creature)) {
        const life::SpeciesDef& sd = world_->life()->species().def(c->species);
        const std::string kind = c->young ? "young " + lowerFirst(sd.name) : lowerFirst(sd.name);
        const Bindings& b = settings_.controls;
        const Result f = world_->canFeed(target_.creature);
        const bool sexed = !sd.milk.item.empty() || !sd.wool.item.empty() || sd.has(life::kMatriarch);
        const std::string sex = !sexed ? "" : c->female ? ", female" : ", male";
        if (c->tame) {
          targetText_ = c->name + " (your " + kind + sex + (c->stay ? ", staying)" : ", following)");
          if (c->eggs > 0) targetText_ += "  " + std::to_string(c->eggs) + (c->eggs == 1 ? " egg" : " eggs");
          if (c->shorn) targetText_ += ", shorn";
          targetColour_ = IM_COL32(170, 225, 255, 245);
          targetHint_ = actionKeys(b, Act::Interact) + (c->eggs > 0 ? ": its card (collect the eggs)" : ": its card");
          const Result mk = world_->canMilk(target_.creature), sh = world_->canShear(target_.creature);
          if (f.ok) targetHint_ += "    " + actionKeys(b, Act::UseItem) + ": feed it (heals)";
          else if (mk.ok) targetHint_ += "    " + actionKeys(b, Act::UseItem) + ": milk her";
          else if (sh.ok) targetHint_ += "    " + actionKeys(b, Act::UseItem) + ": shear it";
          else if (!mk.message.empty()) targetWhy_ = mk.message;
          else if (!sh.message.empty()) targetWhy_ = sh.message;
          if (c->health < c->maxHealth - 0.01f) {
            char hp[32];
            std::snprintf(hp, sizeof hp, "    health %.0f%%", 100.0 * c->health / c->maxHealth);
            targetHint_ += hp;
          }
        } else {
          targetText_ = (c->young ? "Young " + lowerFirst(sd.name) : sd.name) + (sd.enemy() ? "  -  enemy" : "  -  neutral") + sex;
          if (c->perched) targetText_ += ", perched";
          else if (c->flying) targetText_ += ", on the wing";
          else if (c->swimming) targetText_ += ", afloat";
          if (sd.enemy()) targetColour_ = IM_COL32(255, 150, 130, 245);
          if (sd.has(life::kSteal)) targetHint_ = "Steals the food out of your hand: put it away, or hold something else";
          else if (sd.has(life::kHiss)) targetHint_ = "Hisses, then beats you with its wings; it guards the nests about it";
          const Result s = world_->canStrike(target_.creature, eye(), forward());
          const survival::ItemStack& hs = pl.inv.slots[std::size_t(pl.hotbar)];
          const bool shooting = !hs.empty() && rules_.weapon(hs.item).ranged;
          if (!s.ok && !s.message.empty() && !shooting) targetWhy_ = s.message;
          if (sd.tameable()) {
            const survival::ItemStack& h = pl.inv.slots[std::size_t(pl.hotbar)];
            const std::string lays = !sd.lays.empty()                            ? " (tame, it lays an egg a day)"
                                     : !sd.milk.item.empty() && !sd.wool.item.empty() ? " (tame, it gives milk and wool)"
                                     : !sd.milk.item.empty()                       ? " (tame, a female gives milk)"
                                     : !sd.wool.item.empty()                       ? " (tame, it gives wool)"
                                                                                   : "";
            if (f.ok) {
              targetHint_ = actionKeys(b, Act::UseItem) + ": feed it to tame it" + lays;
              if (c->fed > 0) targetHint_ += " (" + std::to_string(c->fed) + " of " + std::to_string(c->feedsNeeded) + ")";
            } else if (!h.empty() && sd.eats(rules_.item(h.item).id) && !f.message.empty()) {
              targetHint_ = f.message;
            } else {
              targetHint_ = "Tame it with " + foodList(sd) + (sd.enemy() ? ": crouch and come slowly" : ": come slowly") + lays;
            }
          }
        }
      }
      break;
    case TargetKind::Carcass:
      can = world_->canButcher(target_.creature, &seconds);
      if (can.ok) targetText_ = can.message;
      else if (const life::Creature* c = world_->life()->find(target_.creature))
        targetText_ = "Dead " + lowerFirst(world_->life()->species().def(c->species).name);
      if (const int n = world_->lodgedIn(target_.creature))
        targetText_ += "  (" + std::to_string(n) + (n == 1 ? " shot" : " shots") + " in it: butcher it to get them back)";
      key = "c" + std::to_string(target_.creature);
      break;
    default: break;
  }
  if (!can.ok && !can.message.empty()) targetWhy_ = can.message;
  // Not aiming at it, but an animal close in front would take the food in your hand, or is yours.
  const survival::ItemStack& handNow = pl.inv.slots[std::size_t(pl.hotbar)];
  const std::string handId = handNow.empty() ? std::string() : rules_.item(handNow.item).id;
  const std::uint32_t nearAnimal =
      target_.kind == TargetKind::Creature ? 0 : animalInFront([&](const life::Creature& c) {
        return c.tame || (world_->life()->species().def(c.species).eats(handId) && world_->canFeed(c.id).ok);
      });
  if (nearAnimal && targetHint_.empty()) {
    const life::Creature& c = *world_->life()->find(nearAnimal);
    const std::string who = c.tame ? c.name : "the " + lowerFirst(world_->life()->species().def(c.species).name);
    if (world_->canFeed(nearAnimal).ok)
      targetHint_ = actionKeys(settings_.controls, Act::UseItem) + ": feed " + who + (c.tame ? "" : " to tame it");
    else if (world_->canMilk(nearAnimal).ok)
      targetHint_ = actionKeys(settings_.controls, Act::UseItem) + ": milk " + who;
    else if (world_->canShear(nearAnimal).ok)
      targetHint_ = actionKeys(settings_.controls, Act::UseItem) + ": shear " + who;
    if (c.tame)
      targetHint_ += (targetHint_.empty() ? "" : "    ") + actionKeys(settings_.controls, Act::Interact) + ": " + who + "'s card";
  }

  // Hold Block to raise your shield.
  {
    const bool want = ((input && pc_.down(Act::Block)) || scriptBlock_) && !buildMode_ && !pl.dead;
    if (want && !pl.blocking && !blockWarned_) {
      const Result b = world_->canBlock();
      if (!b.ok && !b.message.empty()) say(b.message, true);
      blockWarned_ = !b.ok;
    }
    if (!want) blockWarned_ = false;
    world_->setBlocking(want, forward());
  }

  // Hold the left button to work (not behind a raised shield).
  const bool workKey = ((input && pc_.down(Act::Work)) || (scriptWork_ && !pl.dead)) && !buildMode_ && !pl.blocking;
  const survival::ItemStack& inHand = pl.inv.slots[std::size_t(pl.hotbar)];
  const bool ranged = !inHand.empty() && rules_.weapon(inHand.item).ranged && !buildMode_;
  if (ranged) {
    // A bow or sling: hold to draw, let go to shoot.
    work_ = 0;
    workKey_.clear();
    if (workKey) {
      const Result r = world_->drawWeapon(dt);
      if (!r.ok && !r.message.empty() && !drawWarned_) say(r.message, true);
      drawWarned_ = !r.ok;
    } else {
      drawWarned_ = false;
      if (pl.draw >= 0) {
        const Result r = world_->loose(eye(), forward());
        if (!r.message.empty()) say(r.message, !r.ok);
      }
    }
  } else if (workKey && target_.kind == TargetKind::Creature) {
    // Hold to keep swinging: a blow each time what's in your hand is ready again.
    work_ = 0;
    workKey_.clear();
    if (pl.swing <= 0) {
      const Result r = world_->strike(target_.creature, eye(), forward());
      if (r.ok) hitMarker_ = 0.25f;
      if (!r.message.empty()) say(r.message, !r.ok);
    }
  } else if (workKey && can.ok && !key.empty() && seconds > 0) {
    if (key != workKey_) {
      workKey_ = key;
      work_ = 0;
    }
    workNeeded_ = seconds;
    work_ += dt;
    if (work_ >= workNeeded_) {
      Result r;
      if (target_.kind == TargetKind::Feature) {
        r = world_->harvest(target_.feature.id);
        featureCache_.erase(world::chunkKey(std::int64_t(std::floor(target_.feature.x / kChunkM)),
                                            std::int64_t(std::floor(target_.feature.z / kChunkM))));
      } else if (target_.kind == TargetKind::Terrain) {
        r = tilling_ ? world_->till(target_.cell) : world_->dig(target_.cell, target_.face, walk_.sneaking);
        for (const CellPos& c : digArea_)
          featureCache_.erase(world::chunkKey(floorDiv(c.x, world::kChunkCells), floorDiv(c.z, world::kChunkCells)));
        featureCache_.erase(world::chunkKey(floorDiv(target_.cell.x, world::kChunkCells), floorDiv(target_.cell.z, world::kChunkCells)));
      } else if (target_.kind == TargetKind::Part) {
        r = world_->dismantle(target_.part);
      } else if (target_.kind == TargetKind::VesselPart) {
        r = world_->dismantleFrom(target_.vessel, target_.part);
        if (r.ok && !world_->vessel(target_.vessel)) r.message += ": the boat is gone";
      } else if (target_.kind == TargetKind::Carcass) {
        r = world_->butcher(target_.creature);
      }
      say(r.message, !r.ok);
      work_ = 0;
      workKey_.clear();
    }
  } else {
    work_ = 0;
    workKey_.clear();
  }

  // Building ghost: on whatever's nearer along your aim, the world's constructions or a vessel's.
  ghost_ = {};
  ghostVessel_ = 0;
  if (buildMode_ && !held_.empty() && pl.inv.partCount(buildPart_, buildMaterial_) > 0) {
    RayHit hit;
    const DVec3 o = eye(), d = forward();
    PlacerOptions opt;
    opt.leadCycle = leadCycle_;
    const double limit = SurvivalWorld::kReach + 1;
    const bool onWorld = world_->scene().raycast({o.x / kTickM, o.y / kTickM, o.z / kTickM}, d, hit, {}, limit / kTickM);
    std::uint32_t vid = 0;
    RayHit vhit;
    if (world_->raycastVessel(o, d, onWorld ? hit.t * kTickM : limit, vid, vhit)) {
      ghostVessel_ = vid;
      ghost_ = findPlacement(world_->vessel(vid)->scene(), held_, vhit, opt);
    } else if (onWorld) {
      ghost_ = findPlacement(world_->scene(), held_, hit, opt);
    }
  }

  if (!input) return;
  const survival::ItemStack& hand = pl.inv.slots[std::size_t(pl.hotbar)];
  const survival::ItemDef* handDef = hand.empty() ? nullptr : &rules_.item(hand.item);

  if (pc_.pressed(Act::CallPets)) {
    const Result r = world_->callPets();
    say(r.message, !r.ok);
  }
  if (pc_.pressed(Act::Interact)) {
    const std::uint32_t pet = animalInFront([](const life::Creature& c) { return c.tame; });
    if (pet && (target_.kind == TargetKind::Creature || target_.kind == TargetKind::None ||
                target_.kind == TargetKind::Terrain || target_.kind == TargetKind::Feature)) {
      petWindow_ = pet;
      petRelease_ = false;
      std::snprintf(petName_, sizeof petName_, "%s", world_->life()->find(petWindow_)->name.c_str());
    } else if (target_.kind == TargetKind::Spent) {
      const Result r = world_->pickUp(target_.spent);
      say(r.message, !r.ok);
    } else if (target_.kind == TargetKind::Part && world_->scene().find(target_.part) &&
               rules_.parts().part(world_->scene().find(target_.part)->def).function.kind == "rudder") {
      std::uint32_t vid = 0;
      const Result r = world_->launch(target_.part, &vid);
      say(r.ok ? r.message + ". " + actionKeys(settings_.controls, Act::Interact) + " at the rudder to take the helm" : r.message, !r.ok);
    } else if (target_.kind == TargetKind::VesselPart) {
      const survival::Vessel* v = world_->vessel(target_.vessel);
      const PartInstance* p = v ? v->scene().find(target_.part) : nullptr;
      const std::string fn = p ? rules_.parts().part(p->def).function.kind : std::string();
      Result r;
      if (v && v->capsized()) r = world_->rightVessel(target_.vessel);
      else if (fn == "rudder") {
        r = world_->takeHelm(target_.vessel);
        if (r.ok) {
          const Bindings& b = settings_.controls;
          r.message += ": " + actionKeys(b, Act::Accelerate) + "/" + actionKeys(b, Act::Brake) + " row, " + actionKeys(b, Act::SteerLeft) +
                       "/" + actionKeys(b, Act::SteerRight) + " steer, " + actionKeys(b, Act::Sails) + " sails, " +
                       actionKeys(b, Act::GetOut) + " leave";
          helmRudder_ = 0;
          aboard_ = target_.vessel;
        }
      } else if (fn == "anchor") r = world_->toggleAnchor(target_.vessel);
      if (!r.message.empty()) say(r.message, !r.ok);
    } else if (target_.kind == TargetKind::Station) stationWindow_ = target_.station;
    else if (target_.kind == TargetKind::Water || walk_.swimming) {
      const Result r = world_->drinkWater();
      say(r.message, !r.ok);
    }
  }
  // The plot you aim at: its tilled earth, or the crop standing on it.
  const auto plotCell = [&](CellPos& out) {
    if (target_.kind == TargetKind::Terrain && world_->plotAt(target_.cell)) {
      out = target_.cell;
      return true;
    }
    if (target_.kind == TargetKind::Feature)
      if (const survival::Plot* p = world_->plotOfFeature(target_.feature.id)) {
        out = p->cell;
        return true;
      }
    return false;
  };
  if (buildMode_ ? pc_.pressed(Act::PlacePart) : pc_.pressed(Act::UseItem)) {
    Result r;
    bool acted = true;
    if (buildMode_) {
      if (ghost_.valid) {
        for (PartInstance p : placedParts(held_, ghost_.offset)) {
          p.material = buildMaterial_;
          r = ghostVessel_ ? world_->placePartOn(ghostVessel_, p) : world_->placePart(p);
        }
        if (r.ok) r.message.clear();
      } else {
        r = Result::no(pl.inv.partCount(buildPart_, buildMaterial_) > 0 ? (ghost_.reason.empty() ? "It doesn't fit there" : ghost_.reason)
                                                                        : "You have none of those: make them at a workstation");
      }
    } else if (handDef && handDef->placesStation != survival::kHand) {
      CellPos c;
      std::uint32_t vid = 0;
      if (vesselStationGhost(vid, c)) r = world_->placeStationOn(vid, pl.hotbar, c, stationRot_);
      else r = stationGhost(c) ? world_->placeStation(pl.hotbar, c, stationRot_) : Result::no("Aim at flat ground");
    } else if (handDef && handDef->placesTerrain) {
      if (target_.kind == TargetKind::Terrain) {
        const IVec3 n = dirVec(target_.face);
        r = world_->placeTerrain({target_.cell.x + n.x, target_.cell.y + n.y, target_.cell.z + n.z}, pl.hotbar);
        featureCache_.erase(world::chunkKey(floorDiv(target_.cell.x, world::kChunkCells), floorDiv(target_.cell.z, world::kChunkCells)));
        if (r.ok) r.message.clear();
      } else {
        r = Result::no("Aim at the ground");
      }
    } else if (CellPos pc; handDef &&
                           (rules_.cropForSeed(hand.item) != survival::kNoCrop || handDef->id == "pb:pot_of_water" || handDef->id == "pb:compost") &&
                           plotCell(pc)) {
      // Seeds sow the plot you aim at; a pot of water waters it; compost feeds it.
      r = handDef->id == "pb:pot_of_water" ? world_->water(pc, pl.hotbar)
          : handDef->id == "pb:compost"    ? world_->fertilize(pc, pl.hotbar)
                                           : world_->sow(pc, pl.hotbar);
      featureCache_.erase(world::chunkKey(floorDiv(pc.x, world::kChunkCells), floorDiv(pc.z, world::kChunkCells)));
    } else if (const std::uint32_t cow = !handDef || handDef->id != "pb:bucket" || !world_->life()
                                             ? 0
                                             : animalInFront([&](const life::Creature& c) { return world_->canMilk(c.id).ok; })) {
      r = world_->milk(cow);
    } else if (const std::uint32_t ewe = !handDef || !handDef->isTool || handDef->tool.kind != "shears" || !world_->life()
                                             ? 0
                                             : animalInFront([&](const life::Creature& c) { return world_->canShear(c.id).ok; })) {
      r = world_->shear(ewe);
    } else if (const std::uint32_t eater = !handDef || !handDef->isFood || !world_->life()
                                               ? 0
                                               : animalInFront([&](const life::Creature& c) {
                                                   // Only one that would eat it now: a full pet leaves your food to you.
                                                   return world_->life()->species().def(c.species).eats(handDef->id) &&
                                                          world_->canFeed(c.id).ok;
                                                 })) {
      // An animal that eats this, aimed at or close in front: feed it, to tame it or heal it.
      r = world_->feed(eater);
      if (r.ok && r.message.find("is tame") != std::string::npos)
        r.message += " " + actionKeys(settings_.controls, Act::Interact) + " on it: its card. " +
                     actionKeys(settings_.controls, Act::CallPets) + ": call your animals.";
    } else if (handDef && target_.kind == TargetKind::Creature &&
               ((handDef->id == "pb:bucket" && !world_->canMilk(target_.creature).message.empty()) ||
                (handDef->isTool && handDef->tool.kind == "shears" && !world_->canShear(target_.creature).message.empty()))) {
      r = handDef->id == "pb:bucket" ? world_->canMilk(target_.creature) : world_->canShear(target_.creature);
    } else if (handDef && handDef->wearable()) {
      r = world_->putOn(pl.hotbar);
    } else if (handDef && handDef->isFood) {
      r = world_->consume(pl.hotbar);
    } else if (handDef && handDef->id == "pb:fired_pot") {
      r = world_->fillPot(pl.hotbar);
    } else if (target_.kind == TargetKind::Water) {
      r = world_->drinkWater();
    } else if (target_.kind == TargetKind::Station) {
      stationWindow_ = target_.station;
    } else {
      acted = false;
    }
    if (acted) say(r.message, !r.ok);
  }
  if (buildMode_ && pc_.pressed(Act::NextStud)) ++leadCycle_;
}

// ---- Frame -------------------------------------------------------------------------------------------------------------

void SurvivalGame::update(float dt) {
  const double t0 = nowMs();
  struct Timer {
    double t0;
    double& out;
    double& worst;
    ~Timer() {
      const double t = nowMs() - t0;
      out += t;
      worst = std::max(worst, t);
    }
  } timer{t0, perf_.updateMs, perf_.updateWorstMs};
  frameTime_ = dt;
  if (scriptGod_) {
    world_->player().needs.health = 100;
    world_->player().dead = false;
  }
  for (Message& m : messages_) m.age += dt;
  while (!messages_.empty() && messages_.front().age > settings_.messageSeconds) messages_.pop_front();

  // Each step's share of the update, for the stats.
  double lap = t0;
  auto split = [&](double& out) {
    const double t = nowMs();
    out += t - lap;
    lap = t;
  };
  placeOrigin();
  terrain_.setSnowYear(world_->snowYear());
  terrain_.update(eye(), settings_.terrainDistance, natureDistance());
  split(perf_.updTerrainMs);
  water_.update(eye(), settings_.terrainDistance, dt, loading_);
  split(perf_.updWaterMs);
  // Keep only the generated ground within the render distance (or where animals still roam, if that's further) in
  // memory, so exploring a big world doesn't keep every chunk you've passed.
  trimClock_ += dt;
  if (trimClock_ > 2) {
    trimClock_ = 0;
    const DVec3& p = world_->player().pos;
    const int keep = int(std::ceil(std::max(double(settings_.terrainDistance), 180.0) / kChunkM)) + 3;
    world_->terrain().trimCache(std::int64_t(std::floor(p.x / kChunkM)), std::int64_t(std::floor(p.z / kChunkM)), keep);
  }
  split(perf_.updTrimMs);
  updateFeatures();
  split(perf_.updFeaturesMs);

  if (loading_) {
    loadTime_ += dt;
    // Wait for the ground under the player (and a little around) before letting physics run.
    if (terrain_.readyAround(eye(), 2) || loadTime_ > 20) {
      loading_ = false;
      const DVec3& p = world_->player().pos;
      // Not inside the ground (a build or a dig may have changed the spot since the last save).
      if (!world_->vesselUnder(p) && solidBox({p.x - kHalfW, p.y, p.z - kHalfW}, {p.x + kHalfW, p.y + kHeight, p.z + kHalfW})) {
        const std::int64_t x = std::int64_t(std::floor(p.x / kCellM)), z = std::int64_t(std::floor(p.z / kCellM));
        world_->player().pos.y = world_->terrain().surfaceY(x, z) * kPlateM + 0.05;
      }
    }
    return;
  }

  survival::Player& pl = world_->player();
  const bool uiOpen = paused_ || showInventory_ || stationWindow_ != 0 || petWindow_ != 0 || pl.dead || showSettings_;
  if (!noInput_) {
    if (uiOpen && IsCursorHidden()) EnableCursor();
    if (!uiOpen && !IsCursorHidden() && IsWindowFocused()) DisableCursor();
  }

  if (!noInput_) {
    if (buildMode_) pc_.setGroups({ActionGroup::OnFoot, ActionGroup::Building});
    else pc_.setGroups({ActionGroup::OnFoot});
    // Not while typing in a box or choosing a key in Settings.
    const bool keys = !bindingInProgress() && !ImGui::GetIO().WantTextInput;
    if (keys && pc_.pressed(Act::Pause)) {
      if (showSettings_) showSettings_ = false;
      else if (stationWindow_ != 0) stationWindow_ = 0;
      else if (petWindow_ != 0) petWindow_ = 0;
      else if (showInventory_) showInventory_ = false;
      else if (buildMode_) buildMode_ = false;
      else paused_ = !paused_;
    }
    if (keys && !paused_ && !pl.dead && pc_.pressed(Act::Inventory)) {
      showInventory_ = !showInventory_;
      stationWindow_ = 0;
      petWindow_ = 0;
    }
    if (keys && pc_.pressed(Act::Help)) showHelp_ = !showHelp_;
    if (keys && pc_.pressed(Act::Stats)) showStats_ = !showStats_;
    if (keys && pc_.pressed(Act::HideHud)) hideHud_ = !hideHud_;
    // Switching to another window pauses (Settings > Gameplay).
    if (settings_.pauseWhenUnfocused && !IsWindowFocused() && !paused_ && !pl.dead) paused_ = true;
    if (keys && pc_.pressed(Act::Screenshot)) {
      const std::string dir = u8string(u8path(paths::blueprintDir()).parent_path() / "Screenshots");
      paths::ensureDir(dir);
      const std::time_t now = std::time(nullptr);
      char name[64];
      std::strftime(name, sizeof name, "PolyBrick %Y-%m-%d %H-%M-%S.png", std::localtime(&now));
      const std::string path = u8string(u8path(dir) / name);
      TakeScreenshot(path.c_str());
      say("Screenshot saved to " + path);
    }
  }

  if (paused_) return;  // the world stands still while paused

  // Struggling (under 24 fps for most of half a minute): suggest a lower quality, once a session.
  if (!noInput_ && !slowHinted_) {
    slowWatch_ += dt;
    if (dt > 1.0f / 24) slowTime_ += dt;
    if (slowWatch_ > 30) {
      if (slowTime_ > 20 && (settings_.renderScale > 0.7f || settings_.terrainDistance > 130)) {
        say("Running slowly? Try Settings > Graphics > Graphics quality: Medium or Low.");
        slowHinted_ = true;
      }
      slowWatch_ = slowTime_ = 0;
    }
  }
  if (!uiOpen) updateLook(dt);
  updateMovement(dt);
  updateTarget();
  updateActions(dt);
  if (stationWindow_ != 0) {
    const survival::Station* s = world_->station(stationWindow_);
    if (!s) stationWindow_ = 0;
  }

  survival::Activity act;
  act.sprinting = walk_.sprinting && (std::abs(walk_.vel.x) + std::abs(walk_.vel.z) > 1);
  act.working = work_ > 0;
  act.swimming = walk_.swimming;
  act.sneaking = walk_.sneaking;
  act.aboard = aboard_;
  const bool wasDead = pl.dead;
  // Where you stand on the vessel you're aboard, so it carries you (and turns you) as it moves.
  DVec3 rideLocal;
  double rideHeading = 0;
  if (const survival::Vessel* v = world_->vessel(aboard_)) {
    rideLocal = v->toLocal(pl.pos);
    rideHeading = v->heading();
  }
  split(perf_.updMoveMs);
  world_->tick(dt, act);
  if (const survival::Vessel* v = world_->vessel(aboard_)) {
    DVec3 feet = v->toWorld(rideLocal);
    if (world_->helm() == aboard_) world_->helmSpot(aboard_, feet);
    pl.pos = feet;
    double turn = v->heading() - rideHeading;
    if (turn > 3.14159265358979) turn -= 2 * 3.14159265358979;
    if (turn < -3.14159265358979) turn += 2 * 3.14159265358979;
    walk_.yaw += float(turn);
  }
  split(perf_.updWorldMs);
  updateLife(dt);
  split(perf_.updLifeMs);
  if (pl.dead && !wasDead) {
    work_ = 0;
    say(pl.killedBy.empty() ? "You died." : killedText(pl.killedBy), true);
  }

  if (settings_.autosaveMinutes > 0) {
    autosave_ += dt;
    if (autosave_ > settings_.autosaveMinutes * 60.0f) {
      autosave_ = 0;
      if (save()) say("Saved");
    }
  }
}

void SurvivalGame::updateLife(float dt) {
  lifeTime_ += dt;
  hurtFlash_ = std::max(0.0f, hurtFlash_ - dt);
  hitMarker_ = std::max(0.0f, hitMarker_ - dt);
  // The shield comes up quickly and goes down a little slower; a blow on it jolts it.
  shieldUp_ += ((world_->player().blocking ? 1.0f : 0.0f) - shieldUp_) * std::min(1.0f, dt * (world_->player().blocking ? 14.0f : 8.0f));
  shieldJolt_ = std::max(0.0f, shieldJolt_ - dt * 4);
  const life::Ecosystem* eco = world_->life();
  if (!eco) return;
  const DVec3 me = world_->player().pos;
  auto near = [&](DVec3 p, double r) {
    const double dx = p.x - me.x, dz = p.z - me.z;
    return dx * dx + dz * dz < r * r;
  };
  const HitEffects::Blood blood = HitEffects::bloodFrom(settings_.bloodEffects);
  for (const life::HitEvent& h : world_->takeHits()) {
    if (h.victim == life::kPlayer) {
      // Thrown back (and up: an elephant's tusks, a horse's hooves).
      if (!world_->player().dead && !walk_.flying) {
        walk_.vel.x += h.knock.x;
        walk_.vel.z += h.knock.z;
        if (h.knock.y > 0) walk_.vel.y = std::max(walk_.vel.y, h.knock.y);
      }
      if (h.blocked) shieldJolt_ = 1;
      if (h.blocked && h.damage < 0.5f) continue;  // all of it on the shield: no flash
      hurtFlash_ = 0.6f;
      if (const life::Creature* a = eco->find(h.attacker)) hurtFrom_ = a->pos;
      continue;
    }
    if (h.victimSpecies == life::kNoSpecies || !near(h.point, 60)) continue;
    const life::SpeciesDef& sd = eco->species().def(h.victimSpecies);
    const Color body{sd.color[0], sd.color[1], sd.color[2], 255};
    const Color b{sd.blood[0], sd.blood[1], sd.blood[2], 255};
    effects_.spawn(h, body, b, blood);
  }
  for (const life::Notice& n : world_->takeNotices()) {
    const life::Creature* c = eco->find(n.creature);
    if (!c || near(c->pos, 50) || n.always) say(n.text, true);
  }
  const world::Terrain& terrain = world_->terrain();
  effects_.update(dt, [&terrain](double x, double z) {
    return double(terrain.surfaceY(std::int64_t(std::floor(x / kCellM)), std::int64_t(std::floor(z / kCellM)))) * kPlateM;
  });
}

Lighting SurvivalGame::lighting() const {
  Lighting L;
  // The sun and moon where survival::skyAt puts them: higher and longer in summer, low and short in winter.
  const survival::SkyState sky = world_->sky();
  const float sunY = float(sky.sun.y);
  const float day = smooth(-0.12f, 0.25f, sunY);       // 0 night, 1 day
  const float dusk = (1 - smooth(0.0f, 0.35f, std::abs(sunY))) * smooth(-0.25f, 0.0f, sunY);
  // By night the moon lights the land, as brightly as it's full and high; with no moon, only starlight.
  const float moonUp = smooth(-0.05f, 0.2f, float(sky.moon.y));
  const float moon = 0.3f + 0.7f * sky.moonLit * moonUp;
  Vector3 sun{float(sky.sun.x), sunY, float(sky.sun.z)};
  if (sunY < 0) {
    sun = moonUp > 0 ? Vector3{float(sky.moon.x), std::max(0.2f, float(sky.moon.y)), float(sky.moon.z)}
                     : Vector3{-float(sky.sun.x), 0.6f, -float(sky.sun.z)};
    const float l = std::sqrt(sun.x * sun.x + sun.y * sun.y + sun.z * sun.z);
    sun = {sun.x / l, sun.y / l, sun.z / l};
  }
  L.sunDir = sun;
  const Vector3 dayCol{1.0f, 0.96f, 0.88f}, duskCol{1.0f, 0.62f, 0.36f}, moonCol{0.16f * moon, 0.2f * moon, 0.32f * moon};
  L.sunCol = lerp3(lerp3(moonCol, dayCol, day), duskCol, dusk * 0.7f);
  const float nightAmb = 0.85f + 0.3f * sky.moonLit * moonUp;
  L.fillCol = lerp3({0.08f * nightAmb, 0.1f * nightAmb, 0.18f * nightAmb}, {0.75f, 0.84f, 1.0f}, day);
  L.ambSky = lerp3({0.09f * nightAmb, 0.11f * nightAmb, 0.2f * nightAmb}, {0.74f, 0.80f, 0.90f}, day);
  L.ambGround = lerp3({0.05f * nightAmb, 0.05f * nightAmb, 0.07f * nightAmb}, {0.46f, 0.44f, 0.40f}, day);
  // Settings > Graphics > Brightness lifts shadows, mostly at night.
  {
    const float b = 1.0f + (settings_.brightness - 1.0f) * (1.0f - 0.8f * day);
    auto lift = [&](Vector3& v) { v = {v.x * b, v.y * b, v.z * b}; };
    lift(L.ambSky);
    lift(L.ambGround);
    lift(L.fillCol);
  }
  const Color nightSky{12, 18, 36, 255}, daySky{148, 196, 236, 255}, duskSky{236, 150, 96, 255};
  L.sky = lerpC(lerpC(nightSky, daySky, day), duskSky, dusk * 0.6f);
  // Lit fires and furnaces near the camera.
  const DVec3 e = eye();
  std::vector<std::pair<double, Lamp>> lamps;
  for (const survival::Station& s : world_->stations()) {
    const survival::StationDef& d = rules_.station(s.def);
    if (!s.lit || !d.hasLight) continue;
    const DVec3 c = world_->stationCenter(s);
    const double dist = std::hypot(c.x - e.x, c.z - e.z);
    if (dist > 80) continue;
    Lamp l;
    l.pos = r_.rel({c.x, c.y + 0.4, c.z});
    const float power = 1.2f + 2.4f * (1 - day);
    l.color = {d.light[0] / 255.f * power, d.light[1] / 255.f * power, d.light[2] / 255.f * power};
    l.reach = 10;
    lamps.push_back({dist, l});
    // The shader has no glow, so light the flame itself from just in front of it, on the camera's side: a small,
    // strong lamp that makes the faces you see bright whatever the hour.
    if (dist < 45) {
      const DVec3 f{c.x, c.y + 0.25, c.z};
      double vx = e.x - f.x, vy = e.y - f.y, vz = e.z - f.z;
      const double vl = std::max(1e-6, std::sqrt(vx * vx + vy * vy + vz * vz));
      Lamp g;
      g.pos = r_.rel({f.x + vx / vl * 0.45, f.y + vy / vl * 0.45, f.z + vz / vl * 0.45});
      g.color = {d.light[0] / 255.f * 7, d.light[1] / 255.f * 7, d.light[2] / 255.f * 7};
      g.reach = 1.1f;
      lamps.push_back({dist - 0.01, g});
    }
  }
  std::sort(lamps.begin(), lamps.end(), [](auto& x, auto& y) { return x.first < y.first; });
  for (std::size_t i = 0; i < lamps.size() && i < 16; ++i) L.lamps.push_back(lamps[i].second);
  return L;
}

void SurvivalGame::drawWorld() {
  placeOrigin();
  const Camera3D cam = camera();
  ViewSettings view;
  view.viewDistance = settings_.terrainDistance;
  view.detailDistance = settings_.detailDistance;
  view.studGrid = false;
  view.shadowRadius = settings_.sunShadows == 2 ? 50.0f : settings_.sunShadows == 1 ? 25.0f : 0.0f;
  const Lighting L = lighting();
  r_.begin(cam, view, L);
  const DVec3 f = forward();
  const Vector3 fwd{float(f.x), float(f.y), float(f.z)};
  // The sky first, far off round the camera and writing no depth, so everything else draws over it.
  stars_ = nullptr;
  if (sky_.ready()) {
    const survival::SkyState sky = world_->sky();
    const float night = 1 - smooth(-0.2f, 0.02f, float(sky.sun.y));
    if (night > 0.5f && fwd.y > 0.1f) stars_ = sky_.near(sky, fwd, 11);
    rlDisableDepthMask();
    sky_.draw(r_, cam.position, sky, night, L.sky, stars_ != nullptr);
    rlEnableDepthMask();
  }
  // Time and draws per stage, for the stats panel and benchmarks.
  double mark = nowMs();
  std::size_t drawMark = r_.drawCalls(), triMark = r_.triangles();
  auto stage = [&](double& ms, double& draws, double& tris) {
    const double t = nowMs();
    ms += t - mark;
    draws += double(r_.drawCalls() - drawMark);
    tris += double(r_.triangles() - triMark);
    mark = t;
    drawMark = r_.drawCalls();
    triMark = r_.triangles();
  };
  terrain_.draw(r_, eye(), fwd, settings_.terrainDistance);
  stage(perf_.terrainMs, perf_.terrainDraws, perf_.terrainTris);

  // Features: studded up close, merged per chunk further off, only what the camera sees.
  {
    NatureRenderer::Ranges rg;
    rg.near = std::max(8.0f, settings_.detailDistance);
    rg.middle = std::max(rg.near + 10, 64.0f);
    rg.far = natureDistance();
    for (auto& [key, list] : featureCache_) nature_.drawChunk(r_, key, list, cam.position, rg);
    nature_.endFrame();
  }

  // Stations (those aboard a vessel are drawn with it).
  for (const survival::Station& s : world_->stations()) {
    if (s.vessel) continue;
    CellPos lo, hi;
    world_->stationBox(s.def, s.cell, s.rot, lo, hi);
    const Vector3 base = r_.rel({(lo.x + hi.x) * 0.5 * kCellM, lo.y * kPlateM, (lo.z + hi.z) * 0.5 * kCellM});
    const bool aimed = target_.kind == TargetKind::Station && target_.station == s.id;
    nature_.drawStation(r_, s.def, base, s.rot, s.lit, 1, aimed ? 0.15f : 0, WHITE);
  }
  stage(perf_.natureMs, perf_.natureDraws, perf_.natureTris);

  // Parts.
  const PartId hover = target_.kind == TargetKind::Part ? target_.part : 0;
  r_.drawScene(world_->scene(), {}, {}, hover);
  drawVessels();
  stage(perf_.partsMs, perf_.partDraws, perf_.partTris);

  // Animals, and what hits throw off.
  drawCreatures(cam.position, fwd);
  stage(perf_.creaturesMs, perf_.creatureDraws, perf_.creatureTris);

  // What's aimed at.
  if (target_.kind == TargetKind::Terrain && !buildMode_) {
    // The aimed cell, and the rest of the patch a dig would take with it.
    const auto outline = [&](const CellPos& c, Color col) {
      r_.drawBoxOutline({{c.x * kTicksPerStud, c.y * kTicksPerPlate, c.z * kTicksPerStud},
                         {(c.x + 1) * kTicksPerStud, (c.y + 1) * kTicksPerPlate, (c.z + 1) * kTicksPerStud}},
                        col);
    };
    const Color rest = tilling_ ? Color{80, 190, 50, 230} : Color{60, 60, 60, 200};
    for (std::size_t i = 1; i < digArea_.size(); ++i) outline(digArea_[i], rest);
    outline(target_.cell, tilling_ ? Color{40, 140, 20, 255} : Color{20, 20, 20, 255});
  }
  if (target_.kind == TargetKind::Feature && !buildMode_) {
    const world::FeatureDef& d = features_.def(target_.feature.def);
    const double rr = std::max(0.3, double(d.radius)) * target_.feature.scale;
    const double h = std::max(0.25, double(d.height) * target_.feature.scale);
    const world::Feature& ft = target_.feature;
    r_.drawBoxOutline({{std::int64_t((ft.x - rr) / kTickM), std::int64_t(ft.y / kTickM), std::int64_t((ft.z - rr) / kTickM)},
                       {std::int64_t((ft.x + rr) / kTickM), std::int64_t((ft.y + h) / kTickM), std::int64_t((ft.z + rr) / kTickM)}},
                      Color{250, 250, 250, 255});
  }

  // Placement ghosts.
  const survival::Player& pl = world_->player();
  if (buildMode_ && !held_.empty() && ghost_.found) {
    const Color tint = ghost_.valid ? Color{90, 230, 120, 255} : Color{240, 70, 60, 255};
    rlDisableDepthMask();
    const survival::Vessel* gv = world_->vessel(ghostVessel_);
    const Matrix gf = gv ? vesselFrame(*gv) : MatrixIdentity();
    for (PartInstance p : placedParts(held_, ghost_.offset)) {
      p.material = buildMaterial_;
      r_.drawPart(p, 0.6f, 0.35f, tint, 0, gv ? &gf : nullptr);
    }
    rlEnableDepthMask();
  }
  CellPos sc;
  std::uint32_t sv = 0;
  if (!buildMode_ && vesselStationGhost(sv, sc)) {
    const survival::ItemStack& s = pl.inv.slots[std::size_t(pl.hotbar)];
    const survival::StationIndex def = rules_.item(s.item).placesStation;
    CellPos lo, hi;
    world_->stationBox(def, sc, stationRot_, lo, hi);
    const bool ok = world_->canPlaceStationOn(sv, pl.hotbar, sc, stationRot_).ok;
    const Matrix t = MatrixMultiply(MatrixMultiply(MatrixRotateY(float(stationRot_ & 3) * 1.5707963f),
                                                   MatrixTranslate(float((lo.x + hi.x) * 0.5 * kCellM), float(lo.y * kPlateM),
                                                                   float((lo.z + hi.z) * 0.5 * kCellM))),
                                    vesselFrame(*world_->vessel(sv)));
    rlDisableDepthMask();
    nature_.drawStationAt(r_, def, t, false, 0.55f, 0.4f, ok ? Color{90, 230, 120, 255} : Color{240, 70, 60, 255});
    rlEnableDepthMask();
  } else if (!buildMode_ && stationGhost(sc)) {
    const survival::ItemStack& s = pl.inv.slots[std::size_t(pl.hotbar)];
    const survival::StationIndex def = rules_.item(s.item).placesStation;
    CellPos lo, hi;
    world_->stationBox(def, sc, stationRot_, lo, hi);
    const bool ok = world_->canPlaceStation(pl.hotbar, sc, stationRot_).ok;
    const Vector3 base = r_.rel({(lo.x + hi.x) * 0.5 * kCellM, lo.y * kPlateM, (lo.z + hi.z) * 0.5 * kCellM});
    rlDisableDepthMask();
    nature_.drawStation(r_, def, base, stationRot_, false, 0.55f, 0.4f, ok ? Color{90, 230, 120, 255} : Color{240, 70, 60, 255});
    rlEnableDepthMask();
  }

  drawProjectiles();

  // Water last (it's see-through): tropical seas turquoise, cold ones grey-green. Not inside a boat.
  drawVesselLids();
  {
    const float warm = smooth(4.0f, 24.0f, world_->airTemperature(world_->player().pos));
    water_.draw(r_, L, world_->time(), warm);
  }
  // What's in your hand, over everything else nearby.
  drawHeld();
  drawShield();
  r_.end();
  perf_.frames += 1;
  perf_.draws += double(r_.drawCalls());
  perf_.triangles += double(r_.triangles());
}

// ---- Vessels ------------------------------------------------------------------------------------------------------------

Matrix SurvivalGame::vesselFrame(const survival::Vessel& v) const {
  const DVec3 ex = v.dirToWorld({1, 0, 0}), ey = v.dirToWorld({0, 1, 0}), ez = v.dirToWorld({0, 0, 1});
  const Vector3 o = r_.rel(v.pos);
  Matrix m = MatrixIdentity();
  m.m0 = float(ex.x); m.m1 = float(ex.y); m.m2 = float(ex.z);
  m.m4 = float(ey.x); m.m5 = float(ey.y); m.m6 = float(ey.z);
  m.m8 = float(ez.x); m.m9 = float(ez.y); m.m10 = float(ez.z);
  m.m12 = o.x; m.m13 = o.y; m.m14 = o.z;
  return m;
}

namespace {

// A point of a part (its own ticks, maybe fractional) in its lattice, in metres.
DVec3 partPointM(const PartInstance& p, DVec3 v) {
  const IVec3 ax = p.rot.apply({1, 0, 0}), ay = p.rot.apply({0, 1, 0}), az = p.rot.apply({0, 0, 1});
  return {(p.pos.x + ax.x * v.x + ay.x * v.y + az.x * v.z) * kTickM, (p.pos.y + ax.y * v.x + ay.y * v.y + az.y * v.z) * kTickM,
          (p.pos.z + ax.z * v.x + ay.z * v.y + az.z * v.z) * kTickM};
}

// Turning by `angle` about a line through `c` along unit `axis` (all in a lattice's metres).
Matrix turnAbout(DVec3 c, DVec3 axis, float angle) {
  return MatrixMultiply(MatrixMultiply(MatrixTranslate(float(-c.x), float(-c.y), float(-c.z)),
                                       MatrixRotate({float(axis.x), float(axis.y), float(axis.z)}, angle)),
                        MatrixTranslate(float(c.x), float(c.y), float(c.z)));
}

}  // namespace

void SurvivalGame::drawVessels() {
  const PartLibrary& lib = rules_.parts();
  const DVec3 wind = world_->wind();
  for (const auto& vp : world_->vessels()) {
    const survival::Vessel& v = *vp;
    const BrickRenderer::Thing th(r_, r_.rel(v.middle()), float(v.radius()));
    if (!th) continue;
    const Matrix frame = vesselFrame(v);
    const survival::Helm& h = v.helm;
    // A square sail swings round to the wind: square across when it's astern, braced round as it comes abeam.
    const DVec3 fw = v.forward();
    const double wl = std::hypot(wind.x, wind.z);
    float yard = 0;
    if (wl > 0.1 && std::hypot(fw.x, fw.z) > 0.1) {
      const double a = std::atan2(fw.x * wind.z - fw.z * wind.x, fw.x * wind.x + fw.z * wind.z);  // from the heading to downwind
      yard = float(std::clamp(-a * 0.5, -1.05, 1.05));
    }
    const DVec3 up = v.dirToLocal({0, 1, 0});
    const float stroke = std::sin(oarPhase_);
    for (int pass = 0; pass < 2; ++pass) {
      if (pass == 1) rlDisableDepthMask();
      for (const PartInstance& p : v.scene().parts()) {
        const bool clear = p.material < lib.materialCount() && lib.material(p.material).opacity < 0.999f;
        if (clear != (pass == 1)) continue;
        const PartDef& d = lib.part(p.def);
        const std::string& fn = d.function.kind;
        const bool aimed = target_.kind == TargetKind::VesselPart && target_.vessel == v.id && target_.part == p.id;
        if (fn == "oar" && (h.row != 0 || h.rudder != 0) && world_->helm() == v.id) {
          // Sweeping fore and aft about the oarlock, the blade lifted on the way back.
          const DVec3 pivot = partPointM(p, d.function.a), blade = partPointM(p, d.function.b);
          DVec3 out{blade.x - pivot.x, 0, blade.z - pivot.z};
          const double ol = std::hypot(out.x, out.z);
          if (ol > 1e-6) out = {out.x / ol, 0, out.z / ol};
          const DVec3 lift{-out.z, 0, out.x};
          const Matrix m = MatrixMultiply(turnAbout(pivot, {0, 1, 0}, 0.45f * stroke),
                                          turnAbout(pivot, lift, 0.12f * std::max(0.0f, std::cos(oarPhase_))));
          r_.drawPartMoved(p, m, frame, 0);
        } else if (fn == "sail" && h.sails) {
          r_.drawPartMoved(p, turnAbout(partPointM(p, {32 * double(d.bounds.max.x) / 64.0, 0, 5}), up, yard), frame, 1);
        } else {
          const int state = fn == "anchor" ? (v.anchored ? 1 : 0) : 0;
          r_.drawPart(p, 1.0f, aimed ? 0.18f : 0.0f, Color{255, 255, 255, 255}, state, &frame);
        }
      }
      if (pass == 1) rlEnableDepthMask();
    }
    // The anchor's line, down to where it lies.
    DVec3 hw;
    if (v.anchored && v.hawse(hw)) DrawLine3D(r_.rel(hw), r_.rel(v.anchorAt), Color{70, 60, 45, 255});
    // Workstations on its deck.
    for (const survival::Station& s : world_->stations()) {
      if (s.vessel != v.id) continue;
      CellPos lo, hi;
      world_->stationBox(s.def, s.cell, s.rot, lo, hi);
      const Matrix t = MatrixMultiply(MatrixMultiply(MatrixRotateY(float(s.rot & 3) * 1.5707963f),
                                                     MatrixTranslate(float((lo.x + hi.x) * 0.5 * kCellM), float(lo.y * kPlateM),
                                                                     float((lo.z + hi.z) * 0.5 * kCellM))),
                                      frame);
      const bool aimed = target_.kind == TargetKind::Station && target_.station == s.id;
      nature_.drawStationAt(r_, s.def, t, s.lit, 1, aimed ? 0.15f : 0, WHITE);
    }
  }
}

void SurvivalGame::drawVesselLids() {
  if (!lidMatReady_) {
    lidMat_ = LoadMaterialDefault();
    lidMatReady_ = true;
  }
  // Drop the lids of vessels that are gone.
  for (auto it = lids_.begin(); it != lids_.end();) {
    if (!world_->vessel(it->first)) {
      if (it->second.has) UnloadMesh(it->second.mesh);
      it = lids_.erase(it);
    } else {
      ++it;
    }
  }
  const DVec3 e = eye();
  for (const auto& vp : world_->vessels()) {
    const survival::Vessel& v = *vp;
    if (v.flooded() > 0.25f || v.insideTops().empty()) continue;  // swamped: the sea is in it
    if (!r_.inView(r_.rel(v.middle()), float(v.radius()))) continue;
    Lid& lid = lids_[v.id];
    if (!lid.has || lid.revision != v.revision()) {
      if (lid.has) UnloadMesh(lid.mesh);
      lid = {};
      // One flat square over each column of its insides, at y = 0 (moved up to the lid's height when drawn).
      const std::vector<TickBox>& tops = v.insideTops();
      Mesh m{};
      m.vertexCount = int(tops.size() * 6);
      m.triangleCount = int(tops.size() * 2);
      m.vertices = static_cast<float*>(MemAlloc(unsigned(tops.size() * 18 * sizeof(float))));
      float* q = m.vertices;
      for (const TickBox& b : tops) {
        const float x0 = float(b.min.x * kTickM), x1 = float(b.max.x * kTickM), z0 = float(b.min.z * kTickM), z1 = float(b.max.z * kTickM);
        const float c[6][3] = {{x0, 0, z0}, {x0, 0, z1}, {x1, 0, z1}, {x0, 0, z0}, {x1, 0, z1}, {x1, 0, z0}};
        for (const auto& pt : c) {
          q[0] = pt[0];
          q[1] = pt[1];
          q[2] = pt[2];
          q += 3;
        }
      }
      UploadMesh(&m, false);
      lid.mesh = m;
      lid.has = true;
      lid.revision = v.revision();
    }
    // At the lowest top of its insides, or just under your eye if you're down in it: everything below is the boat's.
    std::int64_t lowTop = v.insideTops().front().min.y;
    for (const TickBox& b : v.insideTops()) lowTop = std::min(lowTop, b.min.y);
    double y = double(lowTop) * kTickM;
    y = std::min(y, v.toLocal(e).y - 0.04);
    const Matrix t = MatrixMultiply(MatrixTranslate(0, float(y), 0), vesselFrame(v));
    // Depth only: multiplying by white leaves the colour as it is.
    rlDisableBackfaceCulling();
    BeginBlendMode(BLEND_MULTIPLIED);
    DrawMesh(lid.mesh, lidMat_, t);
    EndBlendMode();
    rlEnableBackfaceCulling();
  }
}

bool SurvivalGame::vesselStationGhost(std::uint32_t& vid, CellPos& cell) const {
  const survival::Player& pl = world_->player();
  const survival::ItemStack& s = pl.inv.slots[std::size_t(pl.hotbar)];
  if (s.empty() || rules_.item(s.item).placesStation == survival::kHand) return false;
  if (target_.kind != TargetKind::VesselPart || target_.face != Dir::PosY) return false;
  CellPos lo, hi;
  world_->stationBox(rules_.item(s.item).placesStation, {0, 0, 0}, stationRot_, lo, hi);
  // Centre the footprint on the aimed cell, standing on the deck's top.
  const std::int64_t x = floorDiv(std::int64_t(std::floor(target_.local.x)), kTicksPerStud);
  const std::int64_t z = floorDiv(std::int64_t(std::floor(target_.local.z)), kTicksPerStud);
  const std::int64_t y = floorDiv(std::int64_t(std::lround(target_.local.y)), kTicksPerPlate);
  cell = {x - hi.x / 2, y, z - hi.z / 2};
  vid = target_.vessel;
  return true;
}

std::string SurvivalGame::helmStatus() const {
  const survival::Vessel* v = world_->vessel(world_->helm());
  if (!v) return {};
  char buf[256];
  // The wind as the helmsman feels it: from ahead, abeam or astern, and which side.
  const DVec3 w = world_->wind(), f = v->forward();
  const double ws = std::hypot(w.x, w.z);
  const double a = std::atan2(f.x * w.z - f.z * w.x, f.x * w.x + f.z * w.z);  // heading to downwind, + to port
  const double from = std::fabs(a) * 180 / 3.14159265358979;                              // 0: from astern, 180: from ahead
  const char* where = from < 35 ? "astern" : from < 75 ? "on the quarter" : from < 115 ? "abeam" : from < 150 ? "on the bow" : "ahead";
  const char* side = from < 35 || from >= 150 ? "" : a > 0 ? " (starboard)" : " (port)";
  std::snprintf(buf, sizeof buf, "%.1f m/s    wind %.0f m/s %s%s    sails %s%s%s", v->speed(), ws, where, side,
                v->helm.sails ? "set" : "furled", v->anchored ? "    anchored" : "",
                v->flooded() > 0.05f ? "    taking water" : "");
  return buf;
}

void SurvivalGame::updateHelm(float dt) {
  survival::Player& pl = world_->player();
  const std::uint32_t id = world_->helm();
  survival::Vessel* v = world_->vessel(id);
  if (!v) return;
  const bool input = !noInput_ && !paused_ && !showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !bindingInProgress() &&
                     !pl.dead;
  pc_.setGroups({ActionGroup::Vehicle});
  survival::Helm h = v->helm;
  float want = 0;
  h.row = 0;
  if (scriptHelm_) {
    h.row = scriptRow_;
    want = scriptRudder_;
    h.sails = scriptSails_;
  }
  if (input) {
    h.row = float(int(pc_.down(Act::Accelerate)) - int(pc_.down(Act::Brake)));
    want = float(int(pc_.down(Act::SteerRight)) - int(pc_.down(Act::SteerLeft)));
    if (pc_.pressed(Act::Sails)) {
      if (v->stats().sails == 0) say("It has no sails: make a mast and a sail, and set them on its deck", true);
      else {
        h.sails = !h.sails;
        say(h.sails ? "Sails set" : "Sails furled");
      }
    }
    if (pc_.pressed(Act::Anchor)) {
      const Result r = world_->toggleAnchor(id);
      say(r.message, !r.ok);
    }
  }
  // Rowing tires you; worn out, you pull feebly.
  if (h.row != 0 && v->stats().oars > 0) {
    pl.needs.stamina = std::max(0.0f, pl.needs.stamina - 3.0f * dt);
    if (pl.needs.stamina < 1) h.row *= 0.4f;
  }
  helmRudder_ += std::clamp(want - helmRudder_, -2.5f * dt, 2.5f * dt);
  h.rudder = helmRudder_;
  world_->steer(h);
  if (h.row != 0 || h.rudder != 0) oarPhase_ += dt * 2.4f * (h.row < 0 ? -1.0f : 1.0f);
  // You stand at the helm, looking where you like.
  DVec3 feet;
  if (world_->helmSpot(id, feet)) {
    pl.pos = feet;
    walk_.pos = feet;
  }
  walk_.vel = {};
  walk_.grounded = true;
  walk_.swimming = false;
  aboard_ = id;
  if (input && (pc_.pressed(Act::GetOut) || v->capsized())) {
    world_->leaveHelm();
    say(v->capsized() ? "Capsized!" : "You leave the helm", v->capsized());
    helmRudder_ = 0;
  }
}

void SurvivalGame::drawCreatures(Vector3 cam, Vector3 /*fwd*/) {
  const life::Ecosystem* eco = world_->life();
  if (!eco || !creatures_.ready()) return;
  const float maxD = std::min(settings_.terrainDistance, settings_.animalDistance);
  const bool bloodOff = HitEffects::bloodFrom(settings_.bloodEffects) == HitEffects::Blood::Off;
  for (const life::Creature& c : eco->creatures()) {
    if (c.mode == life::Mode::Burrowed) continue;
    const Vector3 at = r_.rel(c.pos);
    const float dx = at.x - cam.x, dy = at.y - cam.y, dz = at.z - cam.z;
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d > maxD) continue;
    // Off screen: still alive and moving (pb_life keeps them), just not drawn.
    const life::SpeciesDef& sd = eco->species().def(c.species);
    const float size = std::max({sd.width, sd.height, sd.length}) * c.scale;
    const BrickRenderer::Thing th(r_, {at.x, at.y + size * 0.4f, at.z}, size * 0.75f + 0.5f);
    if (!th) continue;
    float tint = 0;
    Color tc = WHITE;
    if (c.hurt > 0) {
      // A flash when struck: red for animals that bleed (unless blood is off), pale otherwise.
      tint = std::min(1.0f, c.hurt / 0.35f) * 0.55f;
      tc = eco->species().def(c.species).bleeds && !bloodOff ? Color{230, 40, 30, 255} : Color{255, 255, 255, 255};
    } else if ((target_.kind == TargetKind::Creature || target_.kind == TargetKind::Carcass) && target_.creature == c.id) {
      tint = 0.15f;
    }
    creatures_.draw(r_, *eco, c, d, lifeTime_, tint, tc);
  }
  effects_.draw(r_, creatures_, cam, std::min(maxD, 60.0f));
}

namespace {
Vector3 v3n(Vector3 v) {
  const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
  return l > 1e-6f ? Vector3{v.x / l, v.y / l, v.z / l} : Vector3{0, 1, 0};
}
Vector3 v3x(Vector3 a, Vector3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vector3 v3s(Vector3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
Vector3 v3a(Vector3 a, Vector3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
float v3d(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
}  // namespace

void SurvivalGame::drawProjectiles() {
  if (!held3d_.ready()) return;
  for (const survival::Projectile& p : world_->projectiles()) {
    const Vector3 at = r_.rel(p.pos);
    const BrickRenderer::Thing th(r_, at, 1.0f);
    if (!th) continue;
    const survival::ItemDef& d = rules_.item(p.ammo);
    const std::string model = held3d_.modelFor(d);
    const Vector3 dir = v3n({float(p.vel.x), float(p.vel.y), float(p.vel.z)});
    // A spent arrow, dart or javelin stands with its head in the ground. Small ones are drawn larger than life, so a
    // spent one can be found again.
    const bool longOne = model == "arrow" || model == "dart" || model == "javelin";
    const float k = model == "arrow" ? 1.6f : model == "dart" ? 1.2f : model == "javelin" ? 1.0f : 1.5f;
    const float sink = model == "arrow" ? 0.3f : model == "dart" ? 0.55f : 0.62f;
    const Vector3 o = p.landed && longOne ? v3a(at, v3s(dir, -sink * k)) : at;
    HeldRenderer::Frame f = HeldRenderer::along(o, dir);
    held3d_.draw(r_, model, f, Color{d.r, d.g, d.b, 255}, k);
  }
}

void SurvivalGame::drawHeld() {
  const survival::Player& pl = world_->player();
  if (!held3d_.ready() || buildMode_ || pl.dead || !settings_.showHeldItem) return;
  const survival::ItemStack& st = pl.inv.slots[std::size_t(pl.hotbar)];
  if (st.empty()) return;
  const survival::ItemDef& d = rules_.item(st.item);
  const std::string model = held3d_.modelFor(d);
  const Color head{d.r, d.g, d.b, 255};
  const DVec3 e = eye(), fw = forward();
  const Vector3 E = r_.rel(e);
  const Vector3 f = v3n({float(fw.x), float(fw.y), float(fw.z)});
  const Vector3 r = v3n(v3x(f, {0, 1, 0})), u = v3x(r, f);
  auto place = [&](float right, float down, float ahead) {
    return v3a(v3a(v3a(E, v3s(r, right)), v3s(u, -down)), v3s(f, ahead));
  };
  const survival::WeaponStats w = rules_.weapon(st.item);
  // How far through a swing (0..1), or -1. Working (chopping, digging) swings over and over.
  float t = -1;
  const float len = w.ranged ? 0.25f : w.swing;
  if (pl.swing > 0 && len > 0) t = std::clamp(1.0f - pl.swing / len, 0.0f, 1.0f);
  else if (work_ > 0) t = std::fmod(work_ * 1.6f, 1.0f);
  // A quick blow, then back.
  const float k = t < 0 ? 0.0f : t < 0.3f ? t / 0.3f : 1.0f - (t - 0.3f) / 0.7f;
  // Walking sways it a little.
  const float sway = std::sin(walk_.bob * 2.0f) * 0.008f * (settings_.headBob ? 1.0f : 0.0f);
  HeldRenderer::Frame fr;
  const std::string kind = d.isTool ? d.tool.kind : "";
  if (model == "bow") {
    const float df = world_->drawFraction();
    fr.origin = place(-0.10f - 0.04f * df, 0.26f - 0.08f * df + sway, 0.90f);
    // Turned a little, so you see the curve of the limbs; it straightens as you draw.
    fr.z = v3n(v3a(f, v3s(r, -0.55f * (1 - df))));
    fr.y = v3n(v3a(u, v3s(r, -0.65f + 0.3f * df)));
    fr.y = v3n(v3a(fr.y, v3s(fr.z, -v3d(fr.y, fr.z))));
    fr.x = v3x(fr.y, fr.z);
    held3d_.draw(r_, model, fr, head, 0.7f);
    // An arrow on the string, pulled back as you draw.
    const int as = world_->ammoSlot();
    if (as >= 0 && df > 0) {
      const survival::ItemDef& a = rules_.item(pl.inv.slots[std::size_t(as)].item);
      HeldRenderer::Frame af = HeldRenderer::along(v3a(fr.origin, v3a(v3s(fr.z, -0.05f - 0.24f * df), v3s(fr.x, 0.015f))), fr.z);
      held3d_.draw(r_, held3d_.modelFor(a), af, Color{a.r, a.g, a.b, 255}, 0.7f);
    }
    return;
  }
  if (model == "sling") {
    const float df = world_->drawFraction();
    fr.origin = place(0.24f, 0.10f + sway, 0.5f);
    if (df > 0) {  // whirling
      const float phi = lifeTime_ * (8.0f + 10.0f * df);
      fr.y = v3n(v3a(v3s(u, std::cos(phi)), v3s(r, std::sin(phi))));
      fr.origin = place(0.18f, -0.05f, 0.55f);
    } else {
      fr.y = u;
    }
    fr.x = v3n(v3x(fr.y, v3x(f, fr.y)));
    fr.x = v3n(v3a(f, v3s(fr.y, -v3d(f, fr.y))));
    fr.z = v3x(fr.x, fr.y);
    held3d_.draw(r_, model, fr, head);
    return;
  }
  if (kind == "javelin" || kind == "atlatl") {
    // Held level over the shoulder, pointing ahead, and drawn back and up as you wind up.
    const float df = world_->drawFraction();
    const Vector3 ahead = v3n(v3a(f, v3s(u, 0.06f)));
    const Vector3 o = place(0.24f, 0.16f - 0.08f * df + sway, 0.30f - 0.22f * df);
    if (kind == "javelin") {
      fr = HeldRenderer::along(v3a(o, v3s(ahead, 0.15f)), ahead);
      held3d_.draw(r_, model, fr, head, 0.85f);
      return;
    }
    // The atlatl's board runs back from the hand to its hook; the dart lies over it, its butt in the hook.
    const float s = 0.85f;
    fr.y = v3s(ahead, -1);
    fr.z = v3n(v3a(u, v3s(ahead, -v3d(u, ahead))));
    fr.x = v3x(fr.y, fr.z);
    fr.origin = o;
    held3d_.draw(r_, model, fr, head, s);
    const int as = world_->ammoSlot();
    if (as >= 0) {
      const survival::ItemDef& a = rules_.item(pl.inv.slots[std::size_t(as)].item);
      const Vector3 butt = v3a(v3a(o, v3s(fr.y, 0.49f * s)), v3s(fr.z, 0.04f * s));
      held3d_.draw(r_, held3d_.modelFor(a), HeldRenderer::along(v3a(butt, v3s(ahead, 0.62f * s)), ahead),
                   Color{a.r, a.g, a.b, 255}, s);
    }
    return;
  }
  if (kind == "slingshot") {
    // Upright in front, the band towards you; drawing pulls a stone back from it.
    const float df = world_->drawFraction(), s = 0.5f;
    fr.y = u;
    fr.z = f;
    fr.x = v3x(fr.y, fr.z);
    fr.origin = place(0.20f, 0.30f + sway, 0.55f);
    held3d_.draw(r_, model, fr, head, s);
    const int as = world_->ammoSlot();
    if (as >= 0 && df > 0) {
      const survival::ItemDef& a = rules_.item(pl.inv.slots[std::size_t(as)].item);
      const Vector3 at = v3a(v3a(fr.origin, v3s(u, 0.176f * s)), v3s(f, -0.054f * s - 0.2f * df));
      held3d_.draw(r_, held3d_.modelFor(a), HeldRenderer::along(at, f), Color{a.r, a.g, a.b, 255}, 0.6f);
    }
    return;
  }
  // Everything else: a handle in the right hand, the edge forward.
  // tilt: the handle leans forward from upright; lean: it leans in towards the middle; turn: the edge turns left from
  // straight ahead, so you see the blade side on.
  float right = 0.30f, down = 0.34f, ahead = 0.50f, tilt = 0.75f, lean = 0.30f, turn = 0.75f, scale = 0.85f;
  if (kind == "knife") { right = 0.26f; down = 0.28f; ahead = 0.42f; tilt = 1.0f; lean = 0.25f; scale = 1; }
  else if (kind == "sword") { down = 0.36f; ahead = 0.45f; tilt = 0.95f; lean = 0.35f; turn = 1.1f; }
  else if (kind == "spear") { right = 0.26f; down = 0.28f; ahead = -0.1f; tilt = 1.32f; lean = 0.1f; turn = 0; }
  else if (kind == "shovel" || kind == "hoe") { right = 0.3f; down = 0.18f; ahead = 0.40f; tilt = -0.5f; lean = 0.15f; turn = 0.3f; }
  else if (kind == "sickle") { right = 0.26f; down = 0.26f; ahead = 0.42f; tilt = 0.9f; lean = 0.2f; turn = 0.35f; scale = 1; }
  else if (kind == "flail") { down = 0.36f; ahead = 0.42f; tilt = 0.95f; lean = 0.3f; turn = 0.9f; }  // the swingle up and ahead, like a club
  else if (model == "arrow") { right = 0.26f; down = 0.26f; ahead = 0.45f; tilt = 1.3f; lean = 0.1f; turn = 0; scale = 1; }
  else if (model == "stone" || model == "item") { right = 0.26f; down = 0.26f; ahead = 0.45f; tilt = 0.2f; lean = 0; scale = 1; }
  Vector3 y = v3n(v3a(v3a(v3s(u, std::cos(tilt)), v3s(f, std::sin(tilt))), v3s(r, -lean)));
  Vector3 x = v3n(v3a(f, v3s(y, -v3d(f, y))));
  if (kind == "shovel" || kind == "hoe") x = v3s(x, -1);  // the blade below the hand faces forward
  x = v3a(v3s(x, std::cos(turn)), v3s(v3x(y, x), std::sin(turn)));
  const Vector3 z = v3x(x, y);
  fr.origin = place(right, down + sway, ahead);
  if (kind == "spear") {
    fr.origin = v3a(fr.origin, v3s(f, 0.45f * k));  // a thrust
  } else if (k > 0) {
    // A chop: the head comes forward and down.
    const float th = 1.1f * k;
    const Vector3 y2 = v3a(v3s(y, std::cos(th)), v3s(x, std::sin(th)));
    x = v3a(v3s(x, std::cos(th)), v3s(y, -std::sin(th)));
    y = y2;
    fr.origin = v3a(fr.origin, v3a(v3s(f, 0.08f * k), v3s(u, -0.05f * k)));
  }
  fr.x = x;
  fr.y = y;
  fr.z = z;
  held3d_.draw(r_, model, fr, head, scale);
}

void SurvivalGame::drawShield() {
  const survival::Player& pl = world_->player();
  const survival::ItemStack& sh = pl.worn[std::size_t(survival::WornSlot::Shield)];
  if (sh.empty() || !held3d_.ready() || buildMode_ || pl.dead || !settings_.showHeldItem) return;
  const survival::ItemDef& d = rules_.item(sh.item);
  const DVec3 e = eye(), fw = forward();
  const Vector3 E = r_.rel(e);
  const Vector3 f = v3n({float(fw.x), float(fw.y), float(fw.z)});
  const Vector3 r = v3n(v3x(f, {0, 1, 0})), u = v3x(r, f);
  const float k = shieldUp_, j = shieldJolt_ * shieldJolt_;
  // Down at your left side, turned edge-on; raised, it comes across in front, face forward.
  const float right = -0.33f + 0.11f * k, down = 0.30f - 0.13f * k, ahead = 0.55f + 0.08f * k - 0.06f * j;
  const Vector3 o = v3a(v3a(v3a(E, v3s(r, right)), v3s(u, -down)), v3s(f, ahead));
  const float turn = 0.55f * (1 - k) + 0.15f;  // the face turns from facing right to (nearly) forward
  HeldRenderer::Frame fr;
  fr.z = v3n(v3a(v3s(f, std::cos(turn)), v3s(r, std::sin(turn))));
  fr.y = v3n(v3a(u, v3s(fr.z, -v3d(u, fr.z))));
  fr.x = v3x(fr.y, fr.z);
  fr.origin = o;
  held3d_.draw(r_, "shield", fr, Color{d.r, d.g, d.b, 255}, 0.5f);
}

void SurvivalGame::draw() {
  if (loading_) {
    ClearBackground(Color{148, 196, 236, 255});
    rlImGuiBegin();
    ImGui::GetIO().FontGlobalScale = settings_.uiScale;
    drawLoading();
    rlImGuiEnd();
    return;
  }
  const int W = GetScreenWidth(), H = GetScreenHeight();
  if (settings_.renderScale < 0.99f && W > 0 && H > 0) {
    const int w = std::max(64, int(float(W) * settings_.renderScale)), h = std::max(64, int(float(H) * settings_.renderScale));
    if (!scaled_.id || scaledW_ != w || scaledH_ != h) {
      if (scaled_.id) UnloadRenderTexture(scaled_);
      scaled_ = LoadRenderTexture(w, h);
      SetTextureFilter(scaled_.texture, TEXTURE_FILTER_BILINEAR);
      scaledW_ = w;
      scaledH_ = h;
    }
  }
  if (settings_.renderScale < 0.99f && scaled_.id) {
    BeginTextureMode(scaled_);
    drawWorld();
    EndTextureMode();
    DrawTexturePro(scaled_.texture, {0, 0, float(scaledW_), -float(scaledH_)}, {0, 0, float(W), float(H)}, {0, 0}, 0, WHITE);
  } else {
    drawWorld();
  }
  // Under water: tint the view.
  const DVec3 e = eye();
  if (inWater(e)) DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{30, 70, 120, 110});

  const double ui0 = nowMs();
  rlImGuiBegin();
  ImGui::GetIO().FontGlobalScale = settings_.uiScale;
  if (!hideHud_) drawHud();
  drawFpsCorner(settings_);
  if (showInventory_) drawInventory();
  if (stationWindow_ != 0) drawStationWindow();
  if (petWindow_ != 0) drawPetWindow();
  if (showHelp_) drawHelp();
  if (showStats_) drawStats();
  if (world_->player().dead) drawDeath();
  if (paused_) drawPause();
  if (showSettings_ || settingsChanged_) {
    std::string err;
    if (!drawSettingsWindow(settings_, &showSettings_, settingsChanged_, updater_, paths_.settingsFile, err))
      say("Can't save settings: " + err, true);
  }
  rlImGuiEnd();
  perf_.uiMs += nowMs() - ui0;
}

// ---- Interface ---------------------------------------------------------------------------------------------------------

std::string SurvivalGame::itemLabel(ItemIndex item) const {
  // The name on up to two short lines, to fit a slot: "Stone axe" -> "Stone\naxe", "Roasted berries" -> "Roast.\nberries".
  const std::string& n = rules_.item(item).name;
  std::vector<std::string> words;
  std::string w;
  for (char ch : n) {
    if (ch == ' ') {
      if (!w.empty()) words.push_back(w);
      w.clear();
    } else {
      w += ch;
    }
  }
  if (!w.empty()) words.push_back(w);
  auto fit = [](std::string x) {
    if (x.size() > 7) x = x.substr(0, 5) + ".";
    return x;
  };
  if (words.empty()) return {};
  if (words.size() == 1) {
    // One long word goes over two lines: "Camp-" "fire", "Sling-" "shot".
    const std::string& one = words[0];
    if (one.size() <= 7) return one;
    const std::size_t half = (one.size() + 1) / 2;
    return fit(one.substr(0, half)) + "-\n" + fit(one.substr(half));
  }
  std::string second = words[1];
  for (std::size_t i = 2; i < words.size(); ++i) second += " " + words[i];
  return fit(words[0]) + "\n" + fit(second);
}

void SurvivalGame::itemSwatch(ItemIndex item, float size) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const survival::ItemDef& d = rules_.item(item);
  dl->AddRectFilled(p, ImVec2(p.x + size, p.y + size), IM_COL32(d.r, d.g, d.b, 255), 3);
  ImGui::Dummy(ImVec2(size, size));
}

void SurvivalGame::drawHud() {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float W = float(GetScreenWidth()), H = float(GetScreenHeight());
  const float s = settings_.uiScale;
  const survival::Player& pl = world_->player();
  const ImVec2 c(W * 0.5f, H * 0.5f);
  if (!pl.dead && !paused_) drawAnimalNames();
  // Hurt: a red edge, strongest on the side the blow came from.
  if (hurtFlash_ > 0 && !pl.dead && settings_.hurtFlash > 0) {
    const float a = std::min(1.0f, hurtFlash_ / 0.6f) * settings_.hurtFlash;
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    const float e = 70 * s;
    const ImU32 clear = IM_COL32(200, 20, 20, 0);
    const DVec3& p = pl.pos;
    // Where the attacker is, relative to where you face: +1 right, -1 left, +1 ahead, -1 behind.
    const double fx = std::sin(double(walk_.yaw)), fz = std::cos(double(walk_.yaw));
    double ax = hurtFrom_.x - p.x, az = hurtFrom_.z - p.z;
    const double al = std::sqrt(ax * ax + az * az);
    float side = 0, ahead = 0;
    if (al > 0.01) {
      ax /= al;
      az /= al;
      ahead = float(ax * fx + az * fz);
      side = float(-(ax * fz - az * fx));
    }
    const float l = 0.5f + 0.5f * std::max(0.0f, -side), rr = 0.5f + 0.5f * std::max(0.0f, side);
    const float t = 0.5f + 0.5f * std::max(0.0f, ahead), b = 0.5f + 0.5f * std::max(0.0f, -ahead);
    auto edge = [&](ImVec2 a0, ImVec2 a1, ImU32 c0, ImU32 c1, ImU32 c2, ImU32 c3) { bg->AddRectFilledMultiColor(a0, a1, c0, c1, c2, c3); };
    auto k = [&](float f) { return IM_COL32(200, 20, 20, int(150 * a * f)); };
    edge(ImVec2(0, 0), ImVec2(e, H), k(l), clear, clear, k(l));
    edge(ImVec2(W - e, 0), ImVec2(W, H), clear, k(rr), k(rr), clear);
    edge(ImVec2(0, 0), ImVec2(W, e), k(t), k(t), clear, clear);
    edge(ImVec2(0, H - e), ImVec2(W, H), clear, clear, k(b), k(b));
  }
  // Crosshair, and a cross over it when a blow lands.
  if (!pl.dead && !paused_) {
    if (settings_.showCrosshair) {
      const CrosshairColour& cc = kCrosshairColours[settings_.crosshairColour];
      const ImU32 ch = IM_COL32(cc.r, cc.g, cc.b, 210), shadow = IM_COL32(0, 0, 0, 90);
      const float k = 8 * s * settings_.crosshairSize, w = std::max(1.5f, 2 * settings_.crosshairSize);
      dl->AddLine(ImVec2(c.x - k, c.y + 1), ImVec2(c.x + k, c.y + 1), shadow, w);
      dl->AddLine(ImVec2(c.x + 1, c.y - k), ImVec2(c.x + 1, c.y + k), shadow, w);
      dl->AddLine(ImVec2(c.x - k, c.y), ImVec2(c.x + k, c.y), ch, w);
      dl->AddLine(ImVec2(c.x, c.y - k), ImVec2(c.x, c.y + k), ch, w);
    }
    // How far a bow or sling is drawn.
    if (const float df = world_->drawFraction(); df > 0) {
      const float bw = 70 * s, bh = 6 * s, y0 = c.y + 22 * s;
      dl->AddRectFilled(ImVec2(c.x - bw / 2 - 1, y0 - 1), ImVec2(c.x + bw / 2 + 1, y0 + bh + 1), IM_COL32(0, 0, 0, 140), 3);
      dl->AddRectFilled(ImVec2(c.x - bw / 2, y0), ImVec2(c.x - bw / 2 + bw * df, y0 + bh),
                        df >= 1 ? IM_COL32(120, 230, 120, 240) : IM_COL32(240, 210, 90, 230), 3);
    }
    if (hitMarker_ > 0 && settings_.showHitMarker) {
      const ImU32 m = IM_COL32(255, 235, 200, int(255 * std::min(1.0f, hitMarker_ / 0.15f)));
      const float i = 6 * s, o = 13 * s;
      dl->AddLine(ImVec2(c.x - o, c.y - o), ImVec2(c.x - i, c.y - i), m, 2.5f);
      dl->AddLine(ImVec2(c.x + o, c.y - o), ImVec2(c.x + i, c.y - i), m, 2.5f);
      dl->AddLine(ImVec2(c.x - o, c.y + o), ImVec2(c.x - i, c.y + i), m, 2.5f);
      dl->AddLine(ImVec2(c.x + o, c.y + o), ImVec2(c.x + i, c.y + i), m, 2.5f);
    }
  }
  // What you're aiming at, and why you can't.
  auto centred = [&](float y, const std::string& t, ImU32 colr) {
    if (t.empty()) return;
    const ImVec2 sz = ImGui::CalcTextSize(t.c_str());
    dl->AddRectFilled(ImVec2(c.x - sz.x / 2 - 6, y - 3), ImVec2(c.x + sz.x / 2 + 6, y + sz.y + 3), IM_COL32(0, 0, 0, 120), 4);
    dl->AddText(ImVec2(c.x - sz.x / 2, y), colr, t.c_str());
  };
  if (!showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !paused_ && world_->helm()) {
    // At the helm: how it's going, and the keys.
    const Bindings& b = settings_.controls;
    const std::string keys = actionKeys(b, Act::Accelerate) + "/" + actionKeys(b, Act::Brake) + " row    " +
                             actionKeys(b, Act::SteerLeft) + "/" + actionKeys(b, Act::SteerRight) + " steer    " +
                             actionKeys(b, Act::Sails) + " sails    " + actionKeys(b, Act::Anchor) + " anchor    " +
                             actionKeys(b, Act::GetOut) + " leave the helm";
    centred(60 * s, helmStatus(), IM_COL32(235, 240, 255, 240));
    centred(82 * s, keys, IM_COL32(200, 210, 220, 215));
  }
  if (!showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !paused_) {
    if (settings_.showAimText) {
      centred(c.y + 24 * s, targetText_, targetColour_);
      centred(c.y + 46 * s, targetWhy_, IM_COL32(255, 140, 120, 235));
      centred(c.y + (targetWhy_.empty() ? 46 : 68) * s, targetHint_, IM_COL32(200, 240, 190, 235));
    }
    if (work_ > 0 && workNeeded_ > 0) {
      const float w = 160 * s, y = c.y + 70 * s;
      dl->AddRectFilled(ImVec2(c.x - w / 2, y), ImVec2(c.x + w / 2, y + 8 * s), IM_COL32(0, 0, 0, 140), 3);
      dl->AddRectFilled(ImVec2(c.x - w / 2, y), ImVec2(c.x - w / 2 + w * std::min(1.0f, work_ / workNeeded_), y + 8 * s),
                        IM_COL32(250, 210, 90, 230), 3);
    }
    if (buildMode_) {
      std::string t = buildPart_ == kNoPart ? "Building: no parts yet (make some at a workstation)"
                                            : "Building: " + rules_.parts().part(buildPart_).name + " (" +
                                                  rules_.parts().material(buildMaterial_).name + ") x" +
                                                  std::to_string(pl.inv.partCount(buildPart_, buildMaterial_));
      centred(H - 120 * s, t, IM_COL32(190, 240, 200, 255));
      if (!ghost_.valid && ghost_.found && !ghost_.reason.empty()) centred(c.y + 46 * s, ghost_.reason, IM_COL32(255, 140, 120, 235));
    }
  }
  // Clock and place.
  {
    const DVec3& p = pl.pos;
    const world::Column col = world_->terrain().column(std::int64_t(std::floor(p.x / kCellM)), std::int64_t(std::floor(p.z / kCellM)));
    char b[160];
    const survival::Calendar cal = world_->calendar();
    std::snprintf(b, sizeof b, "Day %d of %s, year %d   %s   %s   %.0f C", cal.dayOfSeason, survival::seasonName(cal.season),
                  cal.year, clock(world_->timeOfDay()).c_str(), world::biomeName(col.biome),
                  world_->airTemperature(p) + world_->fireWarmth(p));
    dl->AddRectFilled(ImVec2(10, 10), ImVec2(20 + ImGui::CalcTextSize(b).x, 16 + ImGui::GetFontSize() + 6), IM_COL32(0, 0, 0, 110), 4);
    dl->AddText(ImVec2(15, 13), IM_COL32(255, 255, 255, 230), b);
    float x = 30 + ImGui::CalcTextSize(b).x;
    auto tag = [&](const char* t, ImU32 bgc) {
      const float w = ImGui::CalcTextSize(t).x;
      dl->AddRectFilled(ImVec2(x, 10), ImVec2(x + w + 10, 16 + ImGui::GetFontSize() + 6), bgc, 4);
      dl->AddText(ImVec2(x + 5, 13), IM_COL32(255, 255, 255, 240), t);
      x += w + 16;
    };
    if (pl.poison > 0) tag("Poisoned", IM_COL32(70, 120, 30, 200));
    if (pl.sick > 0) tag("Food poisoning", IM_COL32(110, 120, 40, 210));
    if (pl.tipsy >= survival::kDrunk) tag("Drunk", IM_COL32(120, 50, 90, 210));
    else if (pl.tipsy >= survival::kTipsyLow) tag("Tipsy", IM_COL32(110, 60, 80, 190));
    const survival::DietState ds = survival::dietState(pl.needs);
    if (ds.wellFed) tag("Well fed", IM_COL32(150, 110, 30, 200));
    for (int i = 0; i < survival::kNutrients; ++i)
      if (ds.low[std::size_t(i)])
        tag(survival::dietLowTag(survival::Nutrient(i)), ds.empty[std::size_t(i)] ? IM_COL32(170, 40, 40, 220) : IM_COL32(120, 60, 40, 200));
    if (walk_.sneaking) tag("Sneaking", IM_COL32(40, 40, 60, 170));
  }
  // The constellation you're looking at.
  if (stars_ && !paused_ && !showInventory_) {
    const std::string t = stars_->brightest.empty() ? stars_->name : stars_->name + "  (brightest star: " + stars_->brightest + ")";
    centred(c.y - 70 * s, t, IM_COL32(200, 215, 255, 235));
  }
  if (settings_.showPosition) {
    const DVec3& p = pl.pos;
    float deg = std::fmod(walk_.yaw * 57.29578f, 360.0f);
    if (deg < 0) deg += 360;
    char b[96];
    std::snprintf(b, sizeof b, "x %.1f  y %.1f  z %.1f   facing %.0f deg", p.x, p.y, p.z, deg);
    const float y = 22 + ImGui::GetFontSize();
    dl->AddRectFilled(ImVec2(10, y), ImVec2(20 + ImGui::CalcTextSize(b).x, y + ImGui::GetFontSize() + 6), IM_COL32(0, 0, 0, 110), 4);
    dl->AddText(ImVec2(15, y + 3), IM_COL32(255, 255, 255, 230), b);
  }
  drawHotbar();
  drawNeeds();
  drawMessages();
}

void SurvivalGame::drawHotbar() {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float W = float(GetScreenWidth()), H = float(GetScreenHeight()), s = settings_.uiScale;
  const survival::Player& pl = world_->player();
  const float box = 52 * s, gap = 6 * s;
  const float total = survival::Inventory::kHotbar * box + (survival::Inventory::kHotbar - 1) * gap;
  const float x0 = (W - total) / 2, y0 = H - box - 14 * s;
  for (int i = 0; i < survival::Inventory::kHotbar; ++i) {
    const ImVec2 a(x0 + i * (box + gap), y0), b(a.x + box, a.y + box);
    const bool sel = i == pl.hotbar && !buildMode_;
    dl->AddRectFilled(a, b, IM_COL32(20, 24, 30, 170), 6);
    dl->AddRect(a, b, sel ? IM_COL32(255, 220, 90, 255) : IM_COL32(255, 255, 255, 60), 6, 0, sel ? 3.0f : 1.0f);
    const survival::ItemStack& st = pl.inv.slots[std::size_t(i)];
    if (!st.empty()) {
      const survival::ItemDef& d = rules_.item(st.item);
      const float m = 9 * s;
      dl->AddRectFilled(ImVec2(a.x + m, a.y + m), ImVec2(b.x - m, b.y - m), IM_COL32(d.r, d.g, d.b, 255), 4);
      const std::string lab = itemLabel(st.item);
      const float fs = ImGui::GetFontSize() * 0.8f;
      dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + m + 3, a.y + m + 3), IM_COL32(0, 0, 0, 200), lab.c_str());
      dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + m + 2, a.y + m + 2), IM_COL32(255, 255, 255, 255), lab.c_str());
      if (st.count > 1) {
        const std::string n = std::to_string(st.count);
        const ImVec2 np(b.x - ImGui::CalcTextSize(n.c_str()).x - 4, b.y - ImGui::GetFontSize() - 2);
        dl->AddText(ImVec2(np.x + 1, np.y + 1), IM_COL32(0, 0, 0, 200), n.c_str());
        dl->AddText(np, IM_COL32(255, 255, 255, 255), n.c_str());
      }
      if (d.maxDurability() > 0) {
        const float f = std::clamp(st.durability / d.maxDurability(), 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(a.x + 5, b.y - 6), ImVec2(a.x + 5 + (box - 10) * f, b.y - 3),
                          f > 0.3f ? IM_COL32(120, 220, 120, 255) : IM_COL32(240, 120, 80, 255));
      }
      if (d.wastes()) freshBar(dl, ImVec2(a.x + 5, b.y - 6), ImVec2(b.x - 5, b.y - 3), st.fresh, d.melts());
    }
    const std::string k = std::to_string(i + 1);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 0.7f, ImVec2(b.x - 9 * s, a.y + 1), IM_COL32(255, 255, 255, 150), k.c_str());
  }
  // The selected item's name, above the bar.
  const survival::ItemStack& st = pl.inv.slots[std::size_t(pl.hotbar)];
  if (!st.empty() && !buildMode_) {
    std::string n = rules_.item(st.item).name;
    // A bow or sling says what it has to shoot.
    if (const survival::WeaponStats ws = rules_.weapon(st.item); ws.ranged) {
      const int count = ammoCount(ws.ammo);
      const bool one = count == 1;
      const char* what = ws.ammo == "arrow" ? (one ? "arrow" : "arrows") : ws.ammo == "shot" ? (one ? "stone" : "stones") : "shots";
      n += "  (" + std::to_string(count) + " " + what + ")";
    }
    // Food going off says so.
    if (rules_.item(st.item).perishable()) {
      const survival::FreshStage fs = survival::freshStage(st.fresh);
      if (fs != survival::FreshStage::Fresh) n += std::string("  (") + (fs == survival::FreshStage::Stale ? "stale" : "spoiled") + ")";
    }
    // Food you've had a lot of lately says so, before you eat it.
    if (rules_.item(st.item).isFood) {
      const float v = world_->variety(st.item);
      if (v < 0.99f) n += "  (fills you " + std::to_string(int(std::lround(v * 100))) + "%)";
    }
    const ImVec2 sz = ImGui::CalcTextSize(n.c_str());
    dl->AddText(ImVec2((W - sz.x) / 2, y0 - sz.y - 6), IM_COL32(255, 255, 255, 220), n.c_str());
  }
}

namespace {
// One colour per food group, for the diet bars and tooltips.
ImU32 nutrientColor(survival::Nutrient n, int alpha = 255) {
  switch (n) {
    case survival::Nutrient::Protein: return IM_COL32(214, 96, 86, alpha);
    case survival::Nutrient::Starch: return IM_COL32(226, 186, 96, alpha);
    case survival::Nutrient::Produce: return IM_COL32(104, 200, 92, alpha);
    case survival::Nutrient::Fat: return IM_COL32(150, 140, 236, alpha);
  }
  return IM_COL32(255, 255, 255, alpha);
}
ImVec4 nutrientColor4(survival::Nutrient n) { return ImGui::ColorConvertU32ToFloat4(nutrientColor(n)); }
}  // namespace

void SurvivalGame::drawNeeds() {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float H = float(GetScreenHeight()), s = settings_.uiScale;
  const survival::Needs& n = world_->player().needs;
  struct Bar {
    const char* name;
    float v;
    ImU32 c;
  } bars[] = {{"Health", n.health, IM_COL32(220, 70, 70, 255)},
              {"Food", n.hunger, IM_COL32(230, 150, 60, 255)},
              {"Water", n.thirst, IM_COL32(80, 160, 240, 255)},
              {"Stamina", n.stamina, IM_COL32(230, 220, 90, 255)},
              {"Warmth", n.warmth, IM_COL32(240, 120, 170, 255)}};
  const float w = 180 * s, h = 12 * s, gap = 6 * s;
  float y = H - 6 * (h + gap) - 14 * s;
  for (const Bar& b : bars) {
    const float x = 14 * s;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32(0, 0, 0, 140), 3);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w * std::clamp(b.v / 100.0f, 0.0f, 1.0f), y + h), b.c, 3);
    if (b.v < 20) dl->AddRect(ImVec2(x - 1, y - 1), ImVec2(x + w + 1, y + h + 1), IM_COL32(255, 60, 60, 200), 3.0f, 0, 2.0f);
    dl->AddText(ImVec2(x + w + 9, y + (h - ImGui::GetFontSize()) / 2 + 1), IM_COL32(0, 0, 0, 180), b.name);
    dl->AddText(ImVec2(x + w + 8, y + (h - ImGui::GetFontSize()) / 2), IM_COL32(255, 255, 255, 220), b.name);
    y += h + gap;
  }
  // The diet: four short bars, one per food group. Low ones get a red edge.
  const survival::DietState ds = survival::dietState(n);
  const float x0 = 14 * s, sg = 4 * s, sw = (w - 3 * sg) / 4;
  for (int i = 0; i < survival::kNutrients; ++i) {
    const auto g = survival::Nutrient(i);
    const float x = x0 + i * (sw + sg);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + sw, y + h), IM_COL32(0, 0, 0, 140), 3);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + sw * std::clamp(n[g] / 100.0f, 0.0f, 1.0f), y + h), nutrientColor(g), 3);
    // A tick at the well-fed line.
    dl->AddLine(ImVec2(x + sw * survival::kDietGood / 100, y), ImVec2(x + sw * survival::kDietGood / 100, y + h),
                IM_COL32(255, 255, 255, 90));
    if (ds.low[std::size_t(i)])
      dl->AddRect(ImVec2(x - 1, y - 1), ImVec2(x + sw + 1, y + h + 1), IM_COL32(255, 60, 60, 200), 3.0f, 0, 2.0f);
    const float fs = ImGui::GetFontSize() * 0.7f;
    const char* t = survival::nutrientShort(g);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(x + 3, y + (h - fs) / 2 + 1), IM_COL32(0, 0, 0, 200), t);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(x + 2, y + (h - fs) / 2), IM_COL32(255, 255, 255, 235), t);
  }
  dl->AddText(ImVec2(x0 + w + 9, y + (h - ImGui::GetFontSize()) / 2 + 1), IM_COL32(0, 0, 0, 180),
              ds.wellFed ? "Diet: well fed" : "Diet");
  dl->AddText(ImVec2(x0 + w + 8, y + (h - ImGui::GetFontSize()) / 2),
              ds.wellFed ? IM_COL32(255, 220, 110, 240) : IM_COL32(255, 255, 255, 220), ds.wellFed ? "Diet: well fed" : "Diet");
}

void SurvivalGame::drawMessages() {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float W = float(GetScreenWidth()), s = settings_.uiScale;
  float y = 50 * s;
  for (const Message& m : messages_) {
    const float a = std::clamp(settings_.messageSeconds - m.age, 0.0f, 1.0f);
    const ImVec2 sz = ImGui::CalcTextSize(m.text.c_str());
    const float x = W - sz.x - 20 * s;
    dl->AddRectFilled(ImVec2(x - 6, y - 3), ImVec2(x + sz.x + 6, y + sz.y + 3), IM_COL32(0, 0, 0, int(120 * a)), 4);
    dl->AddText(ImVec2(x, y), m.bad ? IM_COL32(255, 150, 130, int(255 * a)) : IM_COL32(255, 255, 255, int(255 * a)), m.text.c_str());
    y += sz.y + 10;
  }
}

bool SurvivalGame::processRow(std::uint32_t owner, ProcessIndex pi, int id) {
  const survival::ProcessDef& p = rules_.process(pi);
  int maxB = 0;
  const Result can = world_->canQueue(owner, pi, 1, &maxB);
  ImGui::PushID(id);
  bool queued = false;
  // Buttons first, so long recipes never cover them.
  ImGui::BeginDisabled(!can.ok);
  if (ImGui::Button("Make")) {
    const Result r = world_->queue(owner, pi, 1);
    say(r.message, !r.ok);
    queued = r.ok;
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(maxB < 5);
  if (ImGui::Button("x5")) {
    const Result r = world_->queue(owner, pi, 5);
    say(r.message, !r.ok);
    queued = r.ok;
  }
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginGroup();
  if (!can.ok) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
  ImGui::Text("%s  (%.0f s)", p.name.c_str(), p.seconds);
  std::string needs;
  for (const survival::Amount& a : p.inputs) {
    if (!needs.empty()) needs += ", ";
    needs += std::to_string(a.count) + " " + rules_.item(a.item).name + " (" +
             std::to_string(world_->player().inv.count(a.item)) + ")";
  }
  for (const std::string& t : p.tools) needs += (needs.empty() ? "" : "; ") + std::string(std::string("aeiou").find(t.empty() ? char(0) : t[0]) != std::string::npos ? "uses an " : "uses a ") + t;
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
  ImGui::TextWrapped("%s", needs.c_str());
  ImGui::PopStyleColor();
  if (!can.ok) ImGui::PopStyleColor();
  ImGui::EndGroup();
  if (!can.ok && !can.message.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", can.message.c_str());
  ImGui::PopID();
  return queued;
}

void SurvivalGame::drawQueue(std::uint32_t owner) {
  const std::deque<survival::Job>* q = world_->jobs(owner);
  if (!q || q->empty()) return;
  ImGui::SeparatorText("Working on");
  for (std::size_t i = 0; i < q->size(); ++i) {
    const survival::Job& j = (*q)[i];
    const survival::ProcessDef& p = rules_.process(j.process);
    ImGui::PushID(int(i));
    char label[160];
    std::snprintf(label, sizeof label, "%s%s", p.name.c_str(), j.batches > 1 ? (" x" + std::to_string(j.batches)).c_str() : "");
    ImGui::ProgressBar(i == 0 ? j.progress / p.seconds : 0.0f, ImVec2(220 * settings_.uiScale, 0), label);
    ImGui::SameLine();
    if (ImGui::SmallButton("Cancel")) {
      const Result r = world_->cancel(owner, i);
      say(r.message, !r.ok);
      ImGui::PopID();
      break;
    }
    ImGui::PopID();
  }
}

void SurvivalGame::drawInventory() {
  const float s = settings_.uiScale;
  survival::Player& pl = world_->player();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  // Taller on a tall screen, so the pack, worn gear, diet and skills show without scrolling.
  ImGui::SetNextWindowSize(ImVec2(980 * s, std::min(680 * s, float(GetScreenHeight()) - 160)), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Inventory", &showInventory_, ImGuiWindowFlags_NoCollapse)) {
    ImGui::End();
    return;
  }
  const ImGuiStyle& style = ImGui::GetStyle();
  const float packW = 9 * 48 * s + 8 * style.ItemSpacing.x + 2 * style.WindowPadding.x + style.ScrollbarSize + 4;
  ImGui::BeginChild("pack", ImVec2(packW, 0), ImGuiChildFlags_Borders);
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
  ImGui::TextWrapped("Click a slot, then another, to move. Right-click food to eat, or armour and shields to put them on. "
                     "The top row is your hotbar.");
  ImGui::PopStyleColor();
  const float box = 48 * s;
  const survival::Keeping pack = world_->packKeeping();
  const int packPieces = survival::meltingPieces(pl.inv.slots, rules_);
  for (int i = 0; i < survival::Inventory::kSlots; ++i) {
    if (i % 9 != 0) ImGui::SameLine();
    if (i == 9) ImGui::Separator();
    ImGui::PushID(i);
    const survival::ItemStack& st = pl.inv.slots[std::size_t(i)];
    bool right = false;
    if (slotButton(st, box, heldSlot_ == i, pack, &right, packPieces)) {
      if (heldSlot_ < 0) {
        if (!st.empty()) heldSlot_ = i;
      } else {
        pl.inv.move(heldSlot_, i);
        heldSlot_ = -1;
      }
    }
    if (right && !st.empty() && rules_.item(st.item).isFood) {
      const Result r = world_->consume(i);
      say(r.message, !r.ok);
    } else if (right && !st.empty() && rules_.item(st.item).wearable()) {
      const Result r = world_->putOn(i);
      say(r.message, !r.ok);
      heldSlot_ = -1;
    }
    ImGui::PopID();
  }
  drawWorn();
  drawDiet();
  drawSkills();
  ImGui::SeparatorText("Parts");
  if (pl.inv.parts.empty()) ImGui::TextDisabled("No parts yet. Make them at a workbench (wood) or other workstations.");
  for (auto& [k, n] : pl.inv.parts) {
    const bool sel = buildPart_ == k.first && buildMaterial_ == k.second;
    char label[160];
    std::snprintf(label, sizeof label, "%s (%s) x%d", rules_.parts().part(k.first).name.c_str(),
                  rules_.parts().material(k.second).name.c_str(), n);
    if (ImGui::Selectable(label, sel)) {
      selectPart(k.first, k.second);
      buildMode_ = true;
      showInventory_ = false;
    }
  }
  if (!pl.handOutput.empty()) {
    ImGui::SeparatorText("Didn't fit in your pack");
    for (auto& [it, n] : pl.handOutput.items) ImGui::BulletText("%s x%d", rules_.item(it).name.c_str(), n);
    if (ImGui::Button("Take")) say(world_->takeOutput(0).message);
  }
  ImGui::EndChild();
  ImGui::SameLine();
  ImGui::BeginChild("craft", ImVec2(0, 0), ImGuiChildFlags_Borders);
  ImGui::TextUnformatted("Made by hand");
  ImGui::Separator();
  int id = 0;
  for (ProcessIndex p = 0; p < rules_.processes().size(); ++p)
    if (rules_.process(p).station == survival::kHand) processRow(0, p, id++);
  drawQueue(0);
  ImGui::EndChild();
  ImGui::End();
  if (!showInventory_) heldSlot_ = -1;
}

void SurvivalGame::freshBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float fresh, bool melting) const {
  const survival::FreshStage stage = survival::freshStage(fresh);
  const ImU32 c = melting ? IM_COL32(150, 200, 245, 255)  // how much ice is left
                  : stage == survival::FreshStage::Fresh ? IM_COL32(120, 210, 110, 255)
                  : stage == survival::FreshStage::Stale ? IM_COL32(220, 190, 70, 255)
                                                         : IM_COL32(170, 110, 60, 255);
  dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 110), 1);
  dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * std::clamp(fresh, 0.0f, 1.0f), b.y), c, 1);
}

bool SurvivalGame::slotButton(const survival::ItemStack& st, float box, bool held, const survival::Keeping& k, bool* rightClicked,
                              int pieces) {
  ImVec4 bg = st.empty() ? ImVec4(0.24f, 0.26f, 0.30f, 1) : col4(rules_.item(st.item).r, rules_.item(st.item).g, rules_.item(st.item).b);
  if (held) bg = ImVec4(1, 0.85f, 0.35f, 1);
  ImGui::PushStyleColor(ImGuiCol_Button, bg);
  const bool clicked = ImGui::Button("##s", ImVec2(box, box));
  ImGui::PopStyleColor();
  if (rightClicked) *rightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
  if (st.empty()) return clicked;
  const survival::ItemDef& d = rules_.item(st.item);
  const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
  ImDrawList* wdl = ImGui::GetWindowDrawList();
  // White with a shadow reads on any item colour.
  const std::string label = itemLabel(st.item) + (st.count > 1 ? "\n" + std::to_string(st.count) : "");
  const float fs = ImGui::GetFontSize() * 0.8f;
  wdl->AddText(ImGui::GetFont(), fs, ImVec2(p0.x + 4, p0.y + 4), IM_COL32(0, 0, 0, 200), label.c_str());
  wdl->AddText(ImGui::GetFont(), fs, ImVec2(p0.x + 3, p0.y + 3), IM_COL32(255, 255, 255, 255), label.c_str());
  if (d.wastes()) freshBar(wdl, ImVec2(p0.x + 4, p1.y - 6), ImVec2(p1.x - 4, p1.y - 3), st.fresh, d.melts());
  else if (d.maxDurability() > 0) {
    const float f = std::clamp(st.durability / d.maxDurability(), 0.0f, 1.0f);
    wdl->AddRectFilled(ImVec2(p0.x + 4, p1.y - 6), ImVec2(p0.x + 4 + (p1.x - p0.x - 8) * f, p1.y - 3),
                       f > 0.3f ? IM_COL32(120, 220, 120, 255) : IM_COL32(240, 120, 80, 255));
  }
  if (ImGui::IsItemHovered()) {
    ImGui::BeginTooltip();
    ImGui::Text("%s x%d", d.name.c_str(), st.count);
    if (!d.description.empty()) ImGui::TextWrapped("%s", d.description.c_str());
    if (d.perishable()) {
      const survival::FreshStage stage = survival::freshStage(st.fresh);
      const ImVec4 c = stage == survival::FreshStage::Fresh ? ImVec4(0.55f, 0.9f, 0.5f, 1)
                       : stage == survival::FreshStage::Stale ? ImVec4(0.95f, 0.8f, 0.35f, 1) : ImVec4(1, 0.55f, 0.4f, 1);
      ImGui::TextColored(c, "%s", survival::freshLabel(d, st.fresh, k).c_str());
      if (stage == survival::FreshStage::Stale) ImGui::TextDisabled("Stale: it fills you 70%%.");
      if (stage == survival::FreshStage::Spoiled)
        ImGui::TextDisabled("Spoiled: it fills you 40%%, and may give you food poisoning%s.", d.cooked ? " (less likely: it's cooked)" : "");
    }
    if (d.melts()) {
      ImGui::TextColored(ImVec4(0.6f, 0.8f, 1, 1), "%s (%.0f%% left)",
                         survival::freshLabel(d, st.fresh, k, pieces > 0 ? pieces : st.count).c_str(), st.fresh * 100);
      if (k.insulation <= 0) ImGui::TextDisabled("Kept in an icebox, it melts far slower and keeps food cold.");
    }
    if (d.isTool) ImGui::Text("%s, tier %d: %.0f / %d uses", d.tool.kind.c_str(), d.tool.tier, st.durability, d.tool.durability);
    if (d.isTool || d.isAmmo) weaponTooltip(st.item);
    if (d.isFood) foodTooltip(st.item);
    if (d.wearable()) wearTooltip(st.item, st.durability);
    if (d.fuelSeconds > 0) ImGui::Text("Burns for %.0f s", d.fuelSeconds);
    ImGui::EndTooltip();
  }
  return clicked;
}

void SurvivalGame::drawContainerWindow(const survival::Station& st) {
  const survival::StationDef& def = rules_.station(st.def);
  const float s = settings_.uiScale;
  survival::Player& pl = world_->player();
  const std::uint32_t id = st.id;
  world_->catchUp(id);
  bool open = true;
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(560 * s, 0), ImGuiCond_Appearing);
  if (!ImGui::Begin((def.name + "###station").c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    if (!open) stationWindow_ = 0;
    return;
  }
  // Where it stands, and how well food keeps there.
  const float b = world_->burial(st);
  const bool sky = world_->underSky(st);
  const survival::Keeping k = world_->keeping(st);
  const char* where = b >= 0.99f ? "A cellar: deep in the ground, with earth over it"
                      : b > 0 ? "Partly buried: deeper, with earth or bricks over it, would be cooler"
                      : sky   ? "Out in the open: the sun warms it by day"
                              : "In the shade";
  ImGui::TextUnformatted(where);
  const std::vector<survival::ItemStack>* items = world_->contents(id);
  const int pieces = items ? survival::meltingPieces(*items, rules_) : 0;
  const float foodC = k.foodC();
  const float rate = survival::spoilRate(foodC);
  if (k.scale <= 0) ImGui::TextDisabled("Food doesn't spoil in this world.");
  else if (foodC < 0) ImGui::TextColored(ImVec4(0.6f, 0.8f, 1, 1), "%.0f C: frozen. Food keeps %.0fx as long as at 20 C.", foodC, 1 / rate);
  else if (k.iced)
    ImGui::TextColored(ImVec4(0.6f, 0.8f, 1, 1), "Iced: %.0f C inside (%.0f C outside). Food keeps %.1fx as long as at 20 C.",
                       foodC, k.tempC, 1 / rate);
  else ImGui::TextColored(rate <= 1 ? ImVec4(0.55f, 0.9f, 0.5f, 1) : ImVec4(1, 0.7f, 0.45f, 1),
                          "%.0f C now. Food keeps %.1fx as long as at 20 C.", foodC, 1 / rate);
  if (def.insulation > 0 && k.scale > 0) {
    if (!k.iced) {
      ImGui::TextColored(ImVec4(1, 0.7f, 0.45f, 1), "No ice in it: put ice in with the food to keep it at %.0f C.", survival::kIceboxC);
      ImGui::TextDisabled("Cut ice from frozen water with a pick or an axe, or pack snow into it.");
    } else {
      // How long its ice lasts at today's warmth: the fullest stack goes last.
      float most = 0;
      ItemIndex what = survival::kNoItem;
      for (const survival::ItemStack& it : *items)
        if (!it.empty() && rules_.item(it.item).melts() && it.fresh > most) most = it.fresh, what = it.item;
      if (what != survival::kNoItem)
        ImGui::TextDisabled("%d pieces of ice and snow in it. %s.", pieces,
                            survival::freshLabel(rules_.item(what), most, k, pieces).c_str());
      ImGui::TextDisabled("Insulated: ice melts %.0fx slower than in the open. More ice lasts longer.", def.insulation);
    }
  }
  if (def.dryKeep > 1) ImGui::TextDisabled("Sealed: dry food (grain, nuts) keeps %.0fx as long again.", def.dryKeep);
  if (b < 0.99f)
    ImGui::TextDisabled("For a cellar, sink it at least %.0f m into the ground with %.0f m of earth or bricks over it.",
                        survival::SurvivalWorld::kCellarDepthM, survival::SurvivalWorld::kCellarCoverM);
  const float box = 48 * s;
  ImGui::SeparatorText(def.name.c_str());
  ImGui::TextDisabled("Click to take a stack; right-click to take one.");
  for (int i = 0; items && i < int(items->size()); ++i) {
    if (i % 9 != 0) ImGui::SameLine();
    ImGui::PushID(1000 + i);
    bool right = false;
    const survival::ItemStack stack = (*items)[std::size_t(i)];
    if (slotButton(stack, box, false, k, &right, pieces) && !stack.empty()) {
      const Result r = world_->retrieve(id, i);
      if (!r.ok) say(r.message, true);
    } else if (right && !stack.empty()) {
      const Result r = world_->retrieve(id, i, 1);
      if (!r.ok) say(r.message, true);
    }
    ImGui::PopID();
  }
  if (ImGui::Button(def.insulation > 0 ? "Put away food and ice" : "Put away food")) {
    const Result r = world_->storeAll(id, true);
    say(r.message, !r.ok);
  }
  ImGui::SetItemTooltip("Everything in your pack that spoils or melts.");
  ImGui::SameLine();
  if (ImGui::Button("Put away everything")) {
    const Result r = world_->storeAll(id, false);
    say(r.message, !r.ok);
  }
  ImGui::SetItemTooltip("Everything in your pack below the hotbar, and food from the hotbar too.");
  ImGui::SameLine();
  if (ImGui::Button("Take all")) {
    const Result r = world_->takeAll(id);
    say(r.message, !r.ok);
  }
  ImGui::SeparatorText("Your pack");
  ImGui::TextDisabled("Click to put a stack in; right-click to put one in.");
  const survival::Keeping pack = world_->packKeeping();
  const int packPieces = survival::meltingPieces(pl.inv.slots, rules_);
  for (int i = 0; i < survival::Inventory::kSlots; ++i) {
    if (i % 9 != 0) ImGui::SameLine();
    if (i == 9) ImGui::Separator();
    ImGui::PushID(i);
    bool right = false;
    const survival::ItemStack stack = pl.inv.slots[std::size_t(i)];
    if (slotButton(stack, box, false, pack, &right, packPieces) && !stack.empty()) {
      const Result r = world_->store(id, i);
      if (!r.ok) say(r.message, true);
    } else if (right && !stack.empty()) {
      const Result r = world_->store(id, i, 1);
      if (!r.ok) say(r.message, true);
    }
    ImGui::PopID();
  }
  ImGui::Separator();
  if (ImGui::Button("Pick up")) {
    const Result r = world_->pickUpStation(id);
    say(r.message, !r.ok);
    if (r.ok) stationWindow_ = 0;
  }
  ImGui::End();
  if (!open) stationWindow_ = 0;
}

void SurvivalGame::drawStationWindow() {
  const survival::Station* st = world_->station(stationWindow_);
  if (!st) {
    stationWindow_ = 0;
    return;
  }
  const survival::StationDef& def = rules_.station(st->def);
  if (def.container()) {
    drawContainerWindow(*st);
    return;
  }
  const float s = settings_.uiScale;
  survival::Player& pl = world_->player();
  bool open = true;
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(620 * s, 600 * s), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin((def.name + "###station").c_str(), &open, ImGuiWindowFlags_NoCollapse)) {
    ImGui::End();
    if (!open) stationWindow_ = 0;
    return;
  }
  const std::uint32_t id = st->id;
  std::string why;
  const bool working = world_->stationWorking(*st, &why);
  if (working) ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1), "%s", st->queue.empty() ? "Ready" : "Working");
  else ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), "%s", why.c_str());
  if (def.sun) {
    const float sp = world_->stationSpeed(*st);
    const char* how = sp >= 1.4f ? "hot and dry here" : sp >= 0.8f ? "warm enough here" : "slow here: cool or damp";
    ImGui::TextDisabled("Works in the sun, by day under open sky: %.1fx speed (%s).", sp, how);
  }
  if (def.fuel) {
    ImGui::SeparatorText("Fire");
    char f[64];
    std::snprintf(f, sizeof f, "Fuel: %.0f s", st->fuel);
    ImGui::ProgressBar(std::min(1.0f, st->fuel / 600.0f), ImVec2(240 * s, 0), f);
    ImGui::SameLine();
    if (st->lit) {
      if (ImGui::Button("Put out")) say(world_->setLit(id, false).message);
    } else if (ImGui::Button("Light")) {
      const Result r = world_->setLit(id, true);
      say(r.message, !r.ok);
    }
    // Every fuel you carry.
    std::vector<ItemIndex> fuels;
    for (int i = 0; i < survival::Inventory::kSlots; ++i) {
      const survival::ItemStack& it = pl.inv.slots[std::size_t(i)];
      if (!it.empty() && rules_.item(it.item).fuelSeconds > 0 && std::find(fuels.begin(), fuels.end(), it.item) == fuels.end())
        fuels.push_back(it.item);
    }
    if (fuels.empty()) ImGui::TextDisabled("Carry something that burns: logs, sticks, planks, charcoal.");
    for (ItemIndex f2 : fuels) {
      ImGui::PushID(int(f2));
      int slot = -1;
      for (int i = 0; i < survival::Inventory::kSlots && slot < 0; ++i)
        if (pl.inv.slots[std::size_t(i)].item == f2) slot = i;
      char b[96];
      std::snprintf(b, sizeof b, "Add %s (%d)", rules_.item(f2).name.c_str(), pl.inv.count(f2));
      if (ImGui::Button(b) && slot >= 0) {
        const Result r = world_->addFuel(id, slot, 1);
        say(r.message, !r.ok);
      }
      ImGui::SameLine();
      if (ImGui::Button("x5") && slot >= 0) {
        const Result r = world_->addFuel(id, slot, 5);
        say(r.message, !r.ok);
      }
      ImGui::PopID();
    }
  }
  drawQueue(id);
  if (!st->output.empty()) {
    ImGui::SeparatorText("Finished");
    for (auto& [it, n] : st->output.items) ImGui::BulletText("%s x%d", rules_.item(it).name.c_str(), n);
    for (auto& [k, n] : st->output.parts)
      ImGui::BulletText("%s (%s) x%d", rules_.parts().part(k.first).name.c_str(), rules_.parts().material(k.second).name.c_str(), n);
    if (ImGui::Button("Take all")) say(world_->takeOutput(id).message);
  }
  ImGui::SeparatorText("Make");
  ImGui::BeginChild("procs", ImVec2(0, -34 * s));
  int row = 0;
  for (ProcessIndex p = 0; p < rules_.processes().size(); ++p) {
    const survival::ProcessDef& pd = rules_.process(p);
    if (pd.station == st->def && !pd.isPart) processRow(id, p, row++);
  }
  // Parts this station makes, by material.
  std::vector<const survival::ManufacturingRule*> mats;
  for (const survival::ManufacturingRule& m : rules_.manufacturing())
    if (m.station == st->def) mats.push_back(&m);
  if (!mats.empty()) {
    ImGui::SeparatorText("Construction parts");
    if (partMaterialTab_ >= int(mats.size())) partMaterialTab_ = 0;
    for (int i = 0; i < int(mats.size()); ++i) {
      if (i) ImGui::SameLine();
      if (ImGui::RadioButton(rules_.parts().material(mats[std::size_t(i)]->material).name.c_str(), partMaterialTab_ == i)) partMaterialTab_ = i;
    }
    ImGui::SetNextItemWidth(200 * s);
    ImGui::InputTextWithHint("##search", "Search parts", partSearch_, sizeof partSearch_);
    const MaterialIndex mat = mats[std::size_t(partMaterialTab_)]->material;
    std::string q = partSearch_;
    std::transform(q.begin(), q.end(), q.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    std::string lastCat;
    for (PartIndex pi = 0; pi < rules_.parts().parts().size(); ++pi) {
      const ProcessIndex proc = rules_.partProcess(pi, mat);
      if (proc >= rules_.processes().size()) continue;
      const PartDef& pd = rules_.parts().part(pi);
      std::string name = pd.name;
      std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
      if (!q.empty() && name.find(q) == std::string::npos) continue;
      if (pd.category != lastCat) {
        lastCat = pd.category;
        ImGui::TextColored(ImVec4(0.7f, 0.8f, 1, 1), "%s", lastCat.c_str());
      }
      processRow(id, proc, 10000 + int(pi));
    }
  }
  ImGui::EndChild();
  if (ImGui::Button("Pick up")) {
    const Result r = world_->pickUpStation(id);
    say(r.message, !r.ok);
    if (r.ok) stationWindow_ = 0;
  }
  ImGui::SameLine();
  ImGui::TextDisabled("Jobs keep running while you're away.");
  ImGui::End();
  if (!open) stationWindow_ = 0;
}

void SurvivalGame::drawPause() {
  const float s = settings_.uiScale;
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2(float(GetScreenWidth()), float(GetScreenHeight())), IM_COL32(0, 0, 0, 120));
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(300 * s, 0));
  ImGui::Begin("Paused", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
  const ImVec2 bw(-1, 36 * s);
  if (ImGui::Button("Resume", bw)) paused_ = false;
  if (ImGui::Button("Save", bw) && save()) say("Saved");
  if (ImGui::Button("Settings", bw)) showSettings_ = true;
  if (ImGui::Button("Controls", bw)) showHelp_ = !showHelp_;
  if (ImGui::Button("Save and exit to main menu", bw)) exitToMenu_ = true;
  if (ImGui::Button("Save and quit", bw)) quit_ = true;
  ImGui::Separator();
  ImGui::TextDisabled("%s, %s", world_->info().name.c_str(), survival::difficultyName(world_->info().difficulty));
  ImGui::TextDisabled("Seed %llu", (unsigned long long)world_->info().gen.seed);
  ImGui::End();
}

void SurvivalGame::drawDeath() {
  const float s = settings_.uiScale;
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2(float(GetScreenWidth()), float(GetScreenHeight())), IM_COL32(90, 0, 0, 120));
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(340 * s, 0));
  ImGui::Begin("You died", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
  const survival::Needs& n = world_->player().needs;
  const std::string& by = world_->player().killedBy;
  const std::string cause = !by.empty()         ? killedText(by)
                            : n.thirst <= 0     ? "You died of thirst."
                            : n.hunger <= 0     ? "You starved."
                            : n.warmth <= 0     ? "You froze."
                                                : "You died.";
  ImGui::TextUnformatted(cause.c_str());
  ImGui::TextDisabled(survival::difficultyRules(world_->info().difficulty).keepInventory ? "You keep what you carried."
                                                                                       : "What you carried is lost.");
  if (ImGui::Button("Try again", ImVec2(-1, 36 * s))) {
    world_->respawn();
    walk_.vel = {};
  }
  ImGui::End();
}

void SurvivalGame::drawLoading() {
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::Begin("##loading", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize);
  ImGui::Text("Building %s...", world_->info().name.c_str());
  ImGui::TextDisabled("Shaping %zu pieces of land", terrain_.pending());
  ImGui::End();
}

int SurvivalGame::ammoCount(const std::string& kind) const {
  int n = 0;
  for (const survival::ItemStack& s : world_->player().inv.slots)
    if (!s.empty() && rules_.item(s.item).isAmmo && rules_.item(s.item).ammo.kind == kind) n += s.count;
  return n;
}

void SurvivalGame::weaponTooltip(survival::ItemIndex item) const {
  const survival::ItemDef& d = rules_.item(item);
  const ImVec4 dim = ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], good(0.6f, 0.9f, 0.6f, 1);
  if (d.isAmmo) {
    ImGui::Text("Damage %.0f %s at full draw", d.ammo.damage, life::damageTypeId(d.ammo.type));
    if (d.ammo.stagger > 0) ImGui::TextColored(good, "Stuns for up to %.1f s", d.ammo.stagger);
    ImGui::TextColored(dim, "%.0f%% can be picked up again", d.ammo.recover * 100);
    return;
  }
  if (!d.isTool) return;
  const survival::WeaponStats w = rules_.weapon(item);
  if (w.ranged) {
    const int n = ammoCount(w.ammo);
    ImGui::Text("Shoots %s (%d in your pack), power x%.2f", w.ammo == "arrow" ? "arrows" : w.ammo == "shot" ? "stones" : w.ammo.c_str(),
                n, w.power);
    ImGui::Text("Full draw in %.1f s, %.0f m/s", w.draw, w.launch);
    ImGui::TextColored(dim, "Hold to draw, let go to shoot");
    return;
  }
  ImGui::Text("Damage %.0f %s, reach %.1f m, a blow every %.2f s", w.damage, life::damageTypeId(w.type), w.reach, w.swing);
  if (w.sweep > 0) ImGui::TextColored(good, "Sweeps: others in front of you take %.0f%%", w.sweep * 100);
  if (w.stagger > 0) ImGui::TextColored(good, "Stuns for %.1f s, and spoils an attack", w.stagger);
  if (w.charge > 1) ImGui::TextColored(good, "Set against a charge: x%.1f", w.charge);
  if (w.stamina >= 5) ImGui::TextColored(ImVec4(1, 0.7f, 0.5f, 1), "Heavy: %.0f stamina a swing", w.stamina);
}

void SurvivalGame::wearTooltip(survival::ItemIndex item, float durability) const {
  const survival::ItemDef& d = rules_.item(item);
  const ImVec4 dim = ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], good(0.6f, 0.9f, 0.6f, 1), heavy(1, 0.7f, 0.5f, 1);
  if (d.isShield) {
    const survival::ShieldInfo& s = d.shield;
    ImGui::TextColored(good, "Raised, stops %.0f%% of a blow from in front", s.block * 100);
    ImGui::Text("Covers %.0f degrees, %.1f stamina per point stopped", s.arc * 2, s.stamina);
    ImGui::Text("Weight %.1f kg, %.0f / %d left", s.weight, durability, s.durability);
    ImGui::TextColored(dim, "Hold %s to raise it", actionKeys(settings_.controls, Act::Block).c_str());
  } else if (d.isArmor) {
    const survival::ArmorInfo& a = d.armor;
    ImGui::Text("%s: takes away cut %.0f%%, blunt %.0f%%, pierce %.0f%%", a.slot == survival::WornSlot::Head ? "Helmet" : "Body",
                a.cut * 100, a.blunt * 100, a.pierce * 100);
    ImGui::TextColored(a.weight >= 7 ? heavy : dim, "Weight %.1f kg%s", a.weight, a.weight >= 7 ? ": you tire sooner" : "");
    if (a.warmth > 0) ImGui::Text("Warmth +%.0f C", a.warmth);
    ImGui::Text("%.0f / %d left", durability, a.durability);
  }
  ImGui::TextColored(dim, "Right-click (or %s with it in hand) to put it on", actionKeys(settings_.controls, Act::UseItem).c_str());
}

void SurvivalGame::drawWorn() {
  const float s = settings_.uiScale, box = 48 * s;
  survival::Player& pl = world_->player();
  ImGui::SeparatorText("Worn");
  static const char* kNames[survival::kWornSlots] = {"Shield", "Helmet", "Body"};
  for (int k = 0; k < survival::kWornSlots; ++k) {
    if (k) ImGui::SameLine();
    ImGui::PushID(1000 + k);
    const survival::ItemStack& st = pl.worn[std::size_t(k)];
    const ImVec4 bg = st.empty() ? ImVec4(0.18f, 0.20f, 0.23f, 1) : col4(rules_.item(st.item).r, rules_.item(st.item).g, rules_.item(st.item).b);
    ImGui::PushStyleColor(ImGuiCol_Button, bg);
    if (ImGui::Button("##w", ImVec2(box * 1.6f, box))) {
      if (heldSlot_ >= 0) {  // a pack slot picked up: put it on
        const Result r = world_->putOn(heldSlot_);
        say(r.message, !r.ok);
        heldSlot_ = -1;
      } else if (!st.empty()) {
        const Result r = world_->takeOff(survival::WornSlot(k));
        say(r.message, !r.ok);
      }
    }
    ImGui::PopStyleColor();
    const ImVec2 p0 = ImGui::GetItemRectMin();
    const float fs = ImGui::GetFontSize() * 0.8f;
    ImDrawList* wdl = ImGui::GetWindowDrawList();
    const std::string label = st.empty() ? std::string(kNames[k]) : itemLabel(st.item);
    const ImU32 c = st.empty() ? IM_COL32(150, 155, 165, 255) : IM_COL32(255, 255, 255, 255);
    if (!st.empty()) wdl->AddText(ImGui::GetFont(), fs, ImVec2(p0.x + 4, p0.y + 4), IM_COL32(0, 0, 0, 200), label.c_str());
    wdl->AddText(ImGui::GetFont(), fs, ImVec2(p0.x + 3, p0.y + 3), c, label.c_str());
    if (!st.empty()) {
      const survival::ItemDef& d = rules_.item(st.item);
      const float f = std::clamp(st.durability / std::max(1.0f, d.maxDurability()), 0.0f, 1.0f);
      wdl->AddRectFilled(ImVec2(p0.x + 3, p0.y + box - 6), ImVec2(p0.x + 3 + (box * 1.6f - 6) * f, p0.y + box - 3),
                         f > 0.3f ? IM_COL32(110, 210, 110, 255) : IM_COL32(230, 120, 80, 255));
      if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(d.name.c_str());
        wearTooltip(st.item, st.durability);
        ImGui::TextDisabled("Click to take it off");
        ImGui::EndTooltip();
      }
    } else if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Nothing worn. Right-click a %s in your pack to put it on.", k == 0 ? "shield" : k == 1 ? "helmet" : "coat or armour");
    }
    ImGui::PopID();
  }
  // All of it together.
  const float load = world_->load(), warm = world_->wornWarmth();
  ImGui::BeginGroup();
  ImGui::Text("Armour: cut %.0f%%  blunt %.0f%%  pierce %.0f%%", world_->protection(life::DamageType::Cut) * 100,
              world_->protection(life::DamageType::Blunt) * 100, world_->protection(life::DamageType::Pierce) * 100);
  if (load > 0 || warm > 0) {
    const float slower = (1.0f - std::min(0.1f, load * 0.006f)) ;
    ImGui::TextDisabled("Weight %.1f kg (%.0f%% slower)   Warmth +%.0f C", load, (1 - slower) * 100, warm);
  } else {
    ImGui::TextDisabled("Nothing worn");
  }
  ImGui::EndGroup();
}

void SurvivalGame::foodTooltip(survival::ItemIndex item) const {
  const survival::ItemDef& d = rules_.item(item);
  const survival::FoodInfo& f = d.food;
  ImGui::Text("Food +%.0f  Water +%.0f%s", f.hunger, f.thirst, f.health < 0 ? "  (makes you ill)" : "");
  if (f.nourishes()) {
    bool first = true;
    for (int i = 0; i < survival::kNutrients; ++i) {
      const float v = f.nutrients[std::size_t(i)];
      if (v <= 0) continue;
      if (!first) ImGui::SameLine();
      first = false;
      ImGui::TextColored(nutrientColor4(survival::Nutrient(i)), "%s +%.0f", survival::nutrientShort(survival::Nutrient(i)), v);
    }
  }
  if (f.hunger > 0 || f.nourishes()) {
    const float v = world_->variety(item);
    if (v < 0.99f)
      ImGui::TextColored(ImVec4(1, 0.6f, 0.5f, 1), "Fills you %d%% for now: you've had a lot of it lately", int(std::lround(v * 100)));
  }
}

void SurvivalGame::drawDiet() {
  const survival::Needs& n = world_->player().needs;
  const survival::DietState ds = survival::dietState(n);
  ImGui::SeparatorText("Diet");
  for (int i = 0; i < survival::kNutrients; ++i) {
    const auto g = survival::Nutrient(i);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, nutrientColor4(g));
    char lab[48];
    std::snprintf(lab, sizeof lab, "%s %.0f", survival::nutrientName(g), n[g]);
    ImGui::ProgressBar(std::clamp(n[g] / 100.0f, 0.0f, 1.0f), ImVec2(-1, 0), lab);
    ImGui::PopStyleColor();
  }
  if (ds.wellFed) ImGui::TextColored(ImVec4(1, 0.86f, 0.43f, 1), "Well fed: you heal and catch your breath faster, and stay full longer.");
  for (int i = 0; i < survival::kNutrients; ++i)
    if (ds.low[std::size_t(i)]) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.6f, 0.5f, 1));
      ImGui::TextWrapped("%s%s", survival::dietLowEffect(survival::Nutrient(i)), ds.empty[std::size_t(i)] ? " It's empty: it's hurting you." : "");
      ImGui::PopStyleColor();
    }
  if (!ds.wellFed && ds.lowCount() == 0) ImGui::TextDisabled("Keep all four above the line to be well fed.");
  // Foods you've had too much of lately.
  std::string tired;
  for (const auto& [id, f] : world_->player().fatigue) {
    const survival::ItemIndex it = rules_.findItem(id);
    if (it == survival::kNoItem) continue;
    const float v = world_->variety(it);
    if (v < 0.99f) tired += (tired.empty() ? "" : ", ") + rules_.item(it).name + " " + std::to_string(int(std::lround(v * 100))) + "%";
  }
  if (!tired.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    ImGui::TextWrapped("Had a lot of lately (fills you): %s", tired.c_str());
    ImGui::PopStyleColor();
  }
}

void SurvivalGame::drawSkills() {
  ImGui::SeparatorText("Skills");
  for (int i = 0; i < survival::kSkills; ++i) {
    const auto s = survival::Skill(i);
    const int lv = world_->skillLevel(s);
    const float xp = world_->skillXp(s);
    const float lo = lv > 0 ? survival::skillNextLevelXp(lv - 1) : 0.0f, hi = survival::skillNextLevelXp(lv);
    char lab[64];
    std::snprintf(lab, sizeof lab, "%s %d", survival::skillName(s), lv);
    ImGui::ProgressBar(lv >= survival::kSkillMax ? 1.0f : std::clamp((xp - lo) / std::max(1.0f, hi - lo), 0.0f, 1.0f), ImVec2(-1, 0), lab);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", survival::skillBlurb(s));
  }
  ImGui::TextDisabled("Skills rise by doing. Hover one to see what it changes.");
}

void SurvivalGame::drawHelp() {
  auto survivalOnly = [](Act a) { return a != Act::Fly; };
  // The animals, from the species file: enemies, neutrals, and what tames which.
  static std::string footer;
  footer = "Start: pick up fallen branches, loose stones and grass (fibre). Twist fibre into cordage, make a stone axe and "
           "pick, then a workbench. Keep fed, watered and warm.\n\nDigging: a shovel (earth, sand, clay, snow) or a "
           "pick (stone, ice) breaks a patch up to 5 x 5 studs across the face you aim at, as outlined; it takes "
           "what that tool digs and leaves what's under other ground, built on or growing. A patch takes as long, "
           "and tires you and wears the tool as much, as five single digs. Sneak to dig a single stud.\n\nFarming: wild wheat, "
           "barley, rye, carrots, onions, cabbages, potatoes, beans and the rest grow by biome and drop seeds in season. Make a "
           "hoe (planks and a stick at a workbench, or cast one) and hold it: Work on grass or earth turns a 2 x 2 plot, as "
           "outlined. Use seeds on the plot to sow. A pot of water keeps it wet for a few days (a plot by the water's edge "
           "stays wet); three days dry and the crop dies. Each crop has its days to ripen and the warmth it needs: too cold and "
           "it waits, a hard frost kills tender crops (wheat and rye sown in autumn sleep through winter). Reap a ripe crop "
           "with Work; left standing too long it goes over, then rots. Each harvest takes from the earth; beans, soybeans and "
           "peanuts give some back, a fallow plot recovers, and compost (straw, leaves or rot in a compost heap) used on "
           "a plot feeds it. A sickle (flint, or cast or forged) reaps quicker and takes the ripe grain on the plots beside "
           "the one you aim at. Wheat, barley and rye come in as sheaves: thresh them with a flail on a threshing floor for "
           "grain and straw, grind grain or maize at a quern, and bake flour with a pot of water in a bread oven. Cabbage "
           "and salt ferment to sauerkraut in a crock; salt flats in deserts and badlands give salt by hand; straw bundles "
           "into hay for your animals.\n\nOrchards: wild strawberries, blueberries, grape vines and apple, peach, apricot, "
           "orange, lemon and lime trees grow by biome; picking them in season gives fruit and, with luck, a runner, cutting "
           "or sapling. Plant it on a tilled plot like a seed: it grows for a while (water it like any crop), then stays, "
           "and each year in its season sets fruit on a wet, warm day; pick it with Work and the plant bears again next "
           "year. Strawberries bear in spring, blueberries, peaches and apricots in summer, grapes and apples in autumn, "
           "oranges in winter, lemons in winter and spring, limes most of the year (in the tropics, any season). Apples need "
           "a freezing night between crops; a freezing night in the fortnight before summer takes the peach and apricot "
           "blossom; citrus dies in a frost. A grown tree doesn't die of thirst but sets no fruit while it's dry. A hoe grubs "
           "up a tree or bush that isn't in fruit.\n\nBrewing: a crock ferments six grapes and a pot of water into three jugs of "
           "wine, apples into cider, barley into ale, rye bread into kvass, berries or peaches into fruit wine. A barrel (planks "
           "and cord at a workbench) brews by the batch and ages wine into aged wine, which keeps for years. A drink quenches "
           "some thirst and warms you, but goes to your head: tipsy, your hands are slow and the ground sways; drunk, more so; "
           "one too many and you're sick with it. It wears off in a few minutes.\n\nBirds: pigeons, seagulls, wild chickens, "
           "turkeys, peacocks, swans, geese and ducks live by biome. They fly: run at one and it bursts into the air, lands "
           "well off or in a tree, and flocks fly in a V after their leader; chickens, pigeons and peacocks roost in trees at "
           "night. Ducks, geese, swans and gulls float on the water, where no fox can follow. A seagull snatches food out of "
           "your hand: put it away. Geese and swans hiss and beat you with their wings if you come close, and come for whoever "
           "robs a nest near them. Nests (in spring and summer, with eggs) stand about the land and swamps: take the eggs by "
           "hand. Tame a chicken, duck, goose, turkey or peacock with grain and it lays an egg a day: collect them from its "
           "card. Fry eggs and roast poultry at a campfire; feathers fletch arrows better than leaves (six to a batch). Geese "
           "fly south for the winter.\n\nLivestock: cows graze the grasslands, pigs root in the forests and swamps, sheep "
           "and goats keep to the hills and mountains, llamas to the high ground. Every one is male or female, and the "
           "young grow up over a few days. Tame them with hay, grain or fruit (apples for pigs and cows, nuts for pigs). "
           "A cow, goat or ewe of yours gives milk: make a bucket (planks and cord, workbench) and use it on her, once a "
           "day for a cow (four), every day for a goat (two) and a ewe (one); drink milk the day you take it. Sheep and "
           "llamas give wool: forge iron shears (two ingots, anvil) and use them, and the fleece grows back in six days. "
           "Beef, pork and mutton roast at a campfire. Bulls charge if you come at the herd; llamas stand their ground. "
           "Skills (in your pack) rise by doing: digging, farming, "
           "taming, crafting and gathering each get quicker or richer as you go.\n\nFood: what you eat matters as much as how much. "
           "Four food groups run down slowly: protein (meat, nuts, mushrooms), starch (bread, roots, grain), fruit and "
           "greens (berries, greens, cactus, coconut) and fat (nuts, coconut, meat). Keep them all above half and you're "
           "well fed: you heal and recover faster. Let one run low and it costs you (weak, no energy, no healing, or the "
           "cold bites); an empty one hurts. The same food again and again fills you less each time, so mix it up. "
           "Stews at a campfire feed every group at once.\n\nWeapons: each kind fights its own way. Swords are quick and "
           "sweep, hitting others in front of you too. Maces and clubs stun: the animal stops, and loses an attack it "
           "was winding up. Spears reach furthest, and an animal charging at you runs onto the point. War axes hit "
           "hardest but tire you most. Bows and slings: hold the button to draw, let go to shoot; a full draw flies "
           "faster and hits harder. Bows shoot arrows, slings and slingshots stones, an atlatl darts; javelins are "
           "thrown from the hand. Walk over a spent arrow, or aim at it and press Interact, to pick it up; those that "
           "hit an animal come back when you butcher it. Hover a weapon in your pack to see how it fights.\n\n"
           "Armour and shields: right-click one in your pack (or use it from your hand) to put it on. Armour takes "
           "away a share of every blow, by kind (cut, blunt, pierce): mail is best against cuts, plate against "
           "everything, but heavy armour slows you and tires you, and keeps you warm (good in the cold, thirsty in the "
           "heat). Hold Block to raise your shield: it stops a share of blows from in front for stamina, and shoves "
           "the attacker back. Iron: an iron outcrop needs a copper pick or better; smelt the ore into a bloom at a "
           "furnace, then hammer it into an ingot at an anvil (beside the furnace). Steel is iron cooked long with "
           "charcoal.";
  if (const life::Ecosystem* eco = world_->life()) {
    std::string enemies, neutrals, tame;
    for (const life::SpeciesDef& d : eco->species().defs()) {
      std::string& list = d.enemy() ? enemies : neutrals;
      list += (list.empty() ? "" : ", ") + d.name;
      if (d.tameable()) tame += "\n  " + d.name + ": " + foodList(d) + (d.enemy() ? " (crouch as you come)" : "");
    }
    footer += "\n\nEnemies come for you, or for anyone who comes too close: " + enemies + ".\nNeutral animals leave you "
              "alone unless you hurt them or their young: " + neutrals + ".";
    if (!tame.empty())
      footer += "\n\nTaming: hold an animal's food and come slowly; when it comes close, feed it with " +
                actionKeys(settings_.controls, Act::UseItem) + " until it's yours. Your animals follow you; " +
                actionKeys(settings_.controls, Act::Interact) + " on one opens its card (name, follow or stay, set free), and " +
                actionKeys(settings_.controls, Act::CallPets) + " calls them all. The ones that fight defend you." + tame;
  }
  if (drawControlsHelp(settings_, &showHelp_, {ActionGroup::General, ActionGroup::OnFoot, ActionGroup::Building}, survivalOnly,
                       footer.c_str()))
    showSettings_ = true;
}

std::string SurvivalGame::foodList(const life::SpeciesDef& d) const {
  std::string out;
  for (std::size_t i = 0; i < d.tameFoods.size(); ++i) {
    const survival::ItemIndex it = rules_.findItem(d.tameFoods[i]);
    const std::string name = it == survival::kNoItem ? d.tameFoods[i] : lowerFirst(rules_.item(it).name);
    out += (i == 0 ? "" : i + 1 == d.tameFoods.size() ? " or " : ", ") + name;
  }
  return out;
}

std::uint32_t SurvivalGame::animalInFront(const std::function<bool(const life::Creature&)>& want) const {
  const life::Ecosystem* eco = world_->life();
  if (!eco) return 0;
  if (target_.kind == TargetKind::Creature)
    if (const life::Creature* c = eco->find(target_.creature); c && c->alive() && want(*c)) return c->id;
  const DVec3 p = world_->player().pos, f = forward();
  const double fl = std::hypot(f.x, f.z);
  if (fl < 1e-6) return 0;
  std::uint32_t best = 0;
  double bestD = survival::SurvivalWorld::kFeedReach;
  for (const life::Creature& c : eco->creatures()) {
    if (!c.alive() || c.mode == life::Mode::Burrowed) continue;
    const DVec3 m = eco->center(c);
    const double dx = m.x - p.x, dz = m.z - p.z, d = std::hypot(dx, dz);
    if (d > bestD || std::abs(m.y - p.y) > 2.5) continue;
    // Within about 60 degrees of where you look (anything right at your feet counts).
    if (d > 0.6 && (dx * f.x + dz * f.z) / (d * fl) < 0.5) continue;
    if (!want(c)) continue;
    best = c.id;
    bestD = d;
  }
  return best;
}

void SurvivalGame::drawPetWindow() {
  life::Ecosystem* eco = world_->life();
  const life::Creature* c = eco ? eco->find(petWindow_) : nullptr;
  if (!c || !c->tame || !c->alive()) {
    petWindow_ = 0;
    return;
  }
  const std::uint32_t id = c->id;
  const life::SpeciesDef& sd = eco->species().def(c->species);
  const float s = settings_.uiScale;
  bool open = true;
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(400 * s, 0), ImVec2(520 * s, 1e6f));
  if (ImGui::Begin("Your animal###pet", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextDisabled("%s%s", c->young ? "Young " : "", c->young ? lowerFirst(sd.name).c_str() : sd.name.c_str());
    ImGui::SetNextItemWidth(240 * s);
    ImGui::InputText("Name", petName_, sizeof petName_);
    if (ImGui::IsItemDeactivatedAfterEdit()) world_->renamePet(id, petName_);
    char hp[48];
    std::snprintf(hp, sizeof hp, "Health %.0f / %.0f", c->health, c->maxHealth);
    ImGui::ProgressBar(c->maxHealth > 0 ? c->health / c->maxHealth : 0, ImVec2(-1, 0), hp);
    ImGui::Spacing();
    if (ImGui::RadioButton("Follow me", !c->stay)) say(world_->setPetStay(id, false).message);
    ImGui::SameLine();
    if (ImGui::RadioButton("Stay here", c->stay)) say(world_->setPetStay(id, true).message);
    if (!sd.lays.empty()) {
      ImGui::Spacing();
      ImGui::Text("Eggs laid: %d", c->eggs);
      ImGui::SameLine();
      if (c->eggs <= 0) ImGui::BeginDisabled();
      if (ImGui::Button("Collect")) say(world_->collectEggs(id).message);
      if (c->eggs <= 0) ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::TextDisabled("one a day");
    }
    if (!sd.milk.item.empty() || !sd.wool.item.empty()) {
      ImGui::Spacing();
      ImGui::Text("%s%s", c->female ? "Female" : "Male", c->young ? ", still growing" : "");
      if (!sd.milk.item.empty()) {
        if (!c->female) ImGui::TextDisabled("No milk from a male.");
        else if (c->young) ImGui::TextDisabled("Milk once she's grown.");
        else if (!life::Ecosystem::canMilk(*c, sd, world_->clock())) {
          const double next = c->milked + double(sd.milk.days) * world_->daySeconds() - world_->time();
          const int hours = std::max(1, int(std::ceil(next / world_->daySeconds() * 24.0)));
          ImGui::TextDisabled("Milked: ready again in %d %s.", hours, hours == 1 ? "hour" : "hours");
        } else if (sd.milk.days <= 1) {
          ImGui::TextDisabled("Milk: hold a bucket and use it on her (%d a time, once a day).", sd.milk.count);
        } else {
          ImGui::TextDisabled("Milk: hold a bucket and use it on her (%d a time, every %d days).", sd.milk.count, int(sd.milk.days));
        }
      }
      if (!sd.wool.item.empty()) {
        if (c->young) ImGui::TextDisabled("Shear it once it's grown.");
        else if (c->shorn) ImGui::TextDisabled("Shorn: the fleece grows back in %d days.", int(sd.wool.days));
        else ImGui::TextDisabled("Wool: hold shears and use them on it (%d a fleece).", sd.wool.count);
      }
    }
    ImGui::Spacing();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400 * s);
    ImGui::TextWrapped("%s", sd.fighter() ? "Fights for you: it goes for whatever comes at you, and joins in when you strike."
                                          : "Doesn't fight: it runs from danger and comes back to you.");
    ImGui::TextWrapped("Feed it %s to heal it. Far behind, it catches up with you; %s calls every animal of yours nearby.",
                       foodList(sd).c_str(), actionKeys(settings_.controls, Act::CallPets).c_str());
    ImGui::PopTextWrapPos();
    ImGui::Separator();
    if (!petRelease_) {
      if (ImGui::Button("Set free...")) petRelease_ = true;
      ImGui::SameLine();
      if (ImGui::Button("Close")) open = false;
    } else {
      ImGui::TextWrapped("Set %s free? It goes back to the wild.", c->name.c_str());
      if (ImGui::Button("Set free")) {
        say(world_->releasePet(id).message);
        petWindow_ = 0;
      }
      ImGui::SameLine();
      if (ImGui::Button("Keep")) petRelease_ = false;
    }
  }
  ImGui::End();
  if (!open) {
    world_->renamePet(id, petName_);
    petWindow_ = 0;
  }
}

void SurvivalGame::drawAnimalNames() {
  const life::Ecosystem* eco = world_->life();
  if (!eco || !settings_.showAnimalNames) return;
  const Camera3D cam = camera();
  const DVec3 e = eye(), f = forward();
  ImDrawList* dl = ImGui::GetBackgroundDrawList();
  for (const life::Creature& c : eco->creatures()) {
    if (!c.tame || !c.alive()) continue;
    const life::SpeciesDef& sd = eco->species().def(c.species);
    const DVec3 top{c.pos.x, c.pos.y + sd.height * c.scale + 0.35, c.pos.z};
    const double dx = top.x - e.x, dy = top.y - e.y, dz = top.z - e.z, d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d > 45 || d < 0.5 || dx * f.x + dy * f.y + dz * f.z < d * 0.2) continue;  // far, or behind you
    const Vector2 p = GetWorldToScreen(r_.rel(top), cam);
    const std::string t = c.stay ? c.name + " (staying)" : c.name;
    const ImVec2 sz = ImGui::CalcTextSize(t.c_str());
    const int a = int(235 * std::clamp((45 - d) / 10, 0.0, 1.0));
    dl->AddRectFilled(ImVec2(p.x - sz.x / 2 - 5, p.y - sz.y - 4), ImVec2(p.x + sz.x / 2 + 5, p.y + 2), IM_COL32(0, 0, 0, a / 2), 4);
    dl->AddText(ImVec2(p.x - sz.x / 2, p.y - sz.y - 2), IM_COL32(170, 225, 255, a), t.c_str());
    if (c.health < c.maxHealth - 0.01f) {
      const float w = std::max(40.0f, sz.x), frac = c.health / c.maxHealth;
      dl->AddRectFilled(ImVec2(p.x - w / 2, p.y + 4), ImVec2(p.x + w / 2, p.y + 8), IM_COL32(0, 0, 0, a / 2), 2);
      dl->AddRectFilled(ImVec2(p.x - w / 2, p.y + 4), ImVec2(p.x - w / 2 + w * frac, p.y + 8), IM_COL32(120, 220, 110, a), 2);
    }
  }
}

SurvivalGame::Perf SurvivalGame::Perf::since(const Perf& o) const {
  Perf d;
  d.frames = frames - o.frames;
  d.updateMs = updateMs - o.updateMs;
  d.terrainMs = terrainMs - o.terrainMs;
  d.natureMs = natureMs - o.natureMs;
  d.creaturesMs = creaturesMs - o.creaturesMs;
  d.partsMs = partsMs - o.partsMs;
  d.uiMs = uiMs - o.uiMs;
  d.terrainDraws = terrainDraws - o.terrainDraws;
  d.natureDraws = natureDraws - o.natureDraws;
  d.creatureDraws = creatureDraws - o.creatureDraws;
  d.partDraws = partDraws - o.partDraws;
  d.draws = draws - o.draws;
  d.triangles = triangles - o.triangles;
  d.terrainTris = terrainTris - o.terrainTris;
  d.natureTris = natureTris - o.natureTris;
  d.updTerrainMs = updTerrainMs - o.updTerrainMs;
  d.updWaterMs = updWaterMs - o.updWaterMs;
  d.updTrimMs = updTrimMs - o.updTrimMs;
  d.updFeaturesMs = updFeaturesMs - o.updFeaturesMs;
  d.updMoveMs = updMoveMs - o.updMoveMs;
  d.updWorldMs = updWorldMs - o.updWorldMs;
  d.updLifeMs = updLifeMs - o.updLifeMs;
  d.updateWorstMs = updateWorstMs;
  d.creatureTris = creatureTris - o.creatureTris;
  d.partTris = partTris - o.partTris;
  return d;
}

std::string SurvivalGame::perfReport(const Perf& p) const {
  const double n = std::max(1.0, p.frames);
  std::size_t nf = 0;
  for (auto& [k, v] : featureCache_) nf += v.size();
  std::size_t animals = 0, dead = 0;
  if (const life::Ecosystem* eco = world_->life())
    for (const life::Creature& c : eco->creatures()) (c.alive() ? animals : dead) += 1;
  char buf[800];
  std::snprintf(buf, sizeof buf,
                "cpu ms update %.1f (chunks %.1f water %.1f trim %.1f features %.1f moves %.1f world %.1f life %.1f) terrain %.1f nature %.1f animals %.1f builds %.1f ui %.1f; draws %.0f (terrain %.0f "
                "nature %.0f animals %.0f builds %.0f), %.0fk triangles; terrain %zu chunks; features %zu in %zu chunks; "
                "animals %zu + %zu dead; effects %zu bits %zu splats; parts %zu; at %.0f %.0f %.0f",
                p.updateMs / n, p.updTerrainMs / n, p.updWaterMs / n, p.updTrimMs / n, p.updFeaturesMs / n, p.updMoveMs / n,
                p.updWorldMs / n, p.updLifeMs / n, p.terrainMs / n, p.natureMs / n, p.creaturesMs / n, p.partsMs / n, p.uiMs / n, p.draws / n,
                p.terrainDraws / n, p.natureDraws / n, p.creatureDraws / n, p.partDraws / n, p.triangles / n / 1000,
                terrain_.chunkCount(), nf, featureCache_.size(), animals, dead, effects_.bits(), effects_.splats(),
                world_->scene().partCount(), world_->player().pos.x, world_->player().pos.y, world_->player().pos.z);
  return buf;
}

void SurvivalGame::drawStats() {
  ImGui::SetNextWindowPos(ImVec2(10, 50 * settings_.uiScale), ImGuiCond_Always);
  ImGui::Begin("##stats", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
  const DVec3& p = world_->player().pos;
  ImGui::Text("%d fps", GetFPS());
  ImGui::Text("pos %.1f %.1f %.1f", p.x, p.y, p.z);
  ImGui::Text("render distance %.0f m (%d chunks of %.1f m)", settings_.terrainDistance,
              int(std::lround(settings_.terrainDistance / kChunkM)), kChunkM);
  ImGui::Text("terrain: %zu chunks meshed, %zu drawn, %zu triangles, %zu building; %zu chunks of ground in memory",
              terrain_.chunkCount(), terrain_.lastDrawn(), terrain_.lastTriangles(), terrain_.pending(),
              world_->terrain().cachedChunks());
  ImGui::Text("draws %zu, triangles %zu", r_.drawCalls(), r_.triangles());
  if (const Perf pf = perf_.since(statsBase_); pf.frames > 0) {
    const double n = pf.frames;
    ImGui::Text("cpu ms: update %.1f  terrain %.1f  nature %.1f  animals %.1f  builds %.1f  ui %.1f", pf.updateMs / n,
                pf.terrainMs / n, pf.natureMs / n, pf.creaturesMs / n, pf.partsMs / n, pf.uiMs / n);
    ImGui::Text("draws: terrain %.0f  nature %.0f  animals %.0f  builds %.0f", pf.terrainDraws / n, pf.natureDraws / n,
                pf.creatureDraws / n, pf.partDraws / n);
    if (n >= 120) statsBase_ = perf_;
  }
  std::size_t nf = 0;
  for (auto& [k, v] : featureCache_) nf += v.size();
  ImGui::Text("features %zu in %zu chunks", nf, featureCache_.size());
  ImGui::Text("parts %zu, stations %zu", world_->scene().partCount(), world_->stations().size());
  if (const life::Ecosystem* eco = world_->life()) {
    std::size_t alive = 0;
    for (const life::Creature& c : eco->creatures()) alive += c.alive() ? 1 : 0;
    ImGui::Text("animals %zu (%zu dead, %d tame), effects %zu bits %zu splats", alive, eco->creatures().size() - alive,
                eco->tameCount(), effects_.bits(), effects_.splats());
    // The nearest few, and what they're doing.
    const DVec3 p = world_->player().pos;
    std::vector<std::pair<double, const life::Creature*>> nearest;
    for (const life::Creature& c : eco->creatures())
      if (c.alive()) nearest.push_back({std::hypot(c.pos.x - p.x, c.pos.z - p.z), &c});
    std::sort(nearest.begin(), nearest.end(), [](auto& a, auto& b) { return a.first < b.first; });
    for (std::size_t i = 0; i < std::min<std::size_t>(4, nearest.size()); ++i) {
      const life::Creature& c = *nearest[i].second;
      ImGui::Text("  %s %.1f m: %s%s%s", eco->species().def(c.species).name.c_str(), nearest[i].first, life::modeName(c.mode),
                  c.lured ? ", lured" : "", c.tame ? ", tame" : "");
    }
  }
  ImGui::End();
}

}  // namespace pb
