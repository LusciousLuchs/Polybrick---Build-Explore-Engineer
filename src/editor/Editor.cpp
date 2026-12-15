#include "editor/Editor.hpp"

#include "app/SettingsWindow.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>

#include "app/Paths.hpp"
#include "core/blueprint/Blueprint.hpp"
#include "core/util/Utf8Path.hpp"
#include "imgui.h"
#include "rlImGui.hpp"

using namespace foundry::compat;
namespace fs = std::filesystem;

namespace pb {

namespace {

constexpr float kStatusSeconds = 6.0f;
constexpr double kReachM = 40.0;  // walking: how far away you can place and select
const char* kBlueprintExt = ".pbb";


bool contains(const std::vector<PartId>& v, PartId id) { return std::binary_search(v.begin(), v.end(), id); }
void insertSorted(std::vector<PartId>& v, PartId id) {
  auto it = std::lower_bound(v.begin(), v.end(), id);
  if (it == v.end() || *it != id) v.insert(it, id);
}
void eraseSorted(std::vector<PartId>& v, PartId id) {
  auto it = std::lower_bound(v.begin(), v.end(), id);
  if (it != v.end() && *it == id) v.erase(it);
}

Vector3 toVec(DVec3 ticks) {
  return {float(ticks.x * kTickM), float(ticks.y * kTickM), float(ticks.z * kTickM)};
}

ImVec4 imColor(const ColorDef& c) { return ImVec4(c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.0f); }

bool matches(const PartDef& d, const char* search) {
  if (!*search) return true;
  auto lower = [](std::string s) {
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
  };
  const std::string q = lower(search);
  if (lower(d.name).find(q) != std::string::npos) return true;
  for (const std::string& t : d.tags)
    if (lower(t).find(q) != std::string::npos) return true;
  return false;
}

}  // namespace

Editor::Editor(const PartLibrary& lib, BrickRenderer& renderer, Settings& settings, Updater& updater,
               EditorPaths paths)
    : lib_(lib), r_(renderer), settings_(settings), updater_(updater), paths_(std::move(paths)), pc_(settings) {
  session_ = std::make_unique<net::LocalSession>(lib_, settings_.playerName);
  // Start a few steps back from the middle, facing it.
  walk_.pos = {1.2, 0, -5.5};
  walk_.pitch = -0.2f;
  setStatus("Walking: " + actionKeys(settings_.controls, Act::Inventory) + " for the part browser, " +
            actionKeys(settings_.controls, Act::Fly) + " to fly, " + actionKeys(settings_.controls, Act::OrbitView) +
            " for the orbit camera, F1 for every key.");
  color_ = lib_.findColor("pb:signal_red");
  if (color_ == kNone16) color_ = 0;
  material_ = 0;
  std::snprintf(fileName_, sizeof fileName_, "My build");
}

// ---- Edits ----------------------------------------------------------------------------------------------------------

bool Editor::run(Command cmd, const char* what) {
  std::vector<Command> v;
  v.push_back(std::move(cmd));
  return run(std::move(v), what);
}

bool Editor::run(std::vector<Command> cmds, const char* what) {
  std::string err;
  if (!history_.run(session_->client(), std::move(cmds), &err)) {
    setStatus(std::string("Can't ") + what + ": " + err);
    return false;
  }
  dirty_ = autosaveDirty_ = true;
  return true;
}

void Editor::undo() {
  dropHeld();
  std::string err;
  if (!history_.canUndo()) return setStatus("Nothing to undo.");
  if (!history_.undo(session_->client(), &err)) return setStatus("Can't undo: " + err);
  dirty_ = autosaveDirty_ = true;
  setStatus("Undone.");
}

void Editor::redo() {
  dropHeld();
  std::string err;
  if (!history_.canRedo()) return setStatus("Nothing to redo.");
  if (!history_.redo(session_->client(), &err)) return setStatus("Can't redo: " + err);
  dirty_ = autosaveDirty_ = true;
  setStatus("Redone.");
}

void Editor::deleteSelection() {
  if (selection_.empty()) return;
  const std::size_t n = selection_.size();
  if (run(RemoveParts{selection_}, "delete")) {
    selection_.clear();
    setStatus("Deleted " + std::to_string(n) + (n == 1 ? " part." : " parts."));
  }
}

void Editor::copySelection() {
  if (selection_.empty()) return;
  clipboard_.parts.clear();
  for (PartId id : selection_)
    if (const PartInstance* p = scene().find(id)) {
      PartInstance c = *p;
      c.id = 0;
      clipboard_.parts.push_back(c);
    }
  clipboard_.normalize(lib_);
  setStatus("Copied " + std::to_string(clipboard_.parts.size()) + " parts. Ctrl+V to place a copy.");
}

void Editor::paste() {
  if (clipboard_.empty()) return setStatus("Nothing copied yet.");
  dropHeld();
  held_ = clipboard_;
  browserPart_ = kNoPart;
  leadCycle_ = 0;
}

void Editor::grabSelection() {
  if (selection_.empty()) return;
  dropHeld();
  for (PartId id : selection_)
    if (const PartInstance* p = scene().find(id)) held_.parts.push_back(*p);
  moving_ = selection_;
  browserPart_ = kNoPart;
  leadCycle_ = 0;
  setStatus("Moving " + std::to_string(moving_.size()) + " parts. Click to put them down, Esc to cancel.");
}

void Editor::paintSelection(ColorIndex c) {
  if (selection_.empty()) return;
  PaintParts p;
  p.ids = selection_;
  p.colors.assign(selection_.size(), c);
  if (run(p, "paint")) setStatus("Painted " + std::to_string(selection_.size()) + " parts " + lib_.color(c).name + ".");
}

void Editor::dropHeld() {
  held_.parts.clear();
  moving_.clear();
  ghost_ = {};
  browserPart_ = kNoPart;
}

void Editor::holdNewPart(PartIndex def) {
  if (def == kNoPart || def >= lib_.partCount()) return;
  dropHeld();
  const PartDef& d = lib_.part(def);
  MaterialIndex m = material_;
  if (std::find(d.materials.begin(), d.materials.end(), m) == d.materials.end())
    m = d.materials.empty() ? 0 : d.materials.front();
  held_.parts.push_back({0, def, 0, {0, 0, 0}, lastTurn_, color_, m, 0});
  held_.normalize(lib_);
  browserPart_ = def;
  leadCycle_ = 0;
}

void Editor::eyedropper() {
  if (!hoverValid_ || hover_.part == kGround) return;
  const PartInstance* p = scene().find(hover_.part);
  if (!p) return;
  color_ = p->color;
  material_ = p->material;
  lastTurn_ = p->rot;
  holdNewPart(p->def);
  setStatus("Picked " + lib_.part(p->def).name + " in " + lib_.color(p->color).name + ".");
}

// A click on a part: select just it, add it or take it away (Add to the selection), or its whole build.
void Editor::clickSelect(Act how) {
  if (!hoverValid_ || hover_.part == kGround) {
    if (how == Act::Work) selection_.clear();
    return;
  }
  if (how == Act::AddSelect) {
    if (contains(selection_, hover_.part)) eraseSorted(selection_, hover_.part);
    else insertSorted(selection_, hover_.part);
  } else if (how == Act::SelectBuild) {
    selection_ = scene().assemblyOf(hover_.part);
    std::sort(selection_.begin(), selection_.end());
  } else {
    selection_ = {hover_.part};
  }
}

void Editor::selectAll() {
  selection_.clear();
  for (const PartInstance& p : scene().parts()) selection_.push_back(p.id);
  std::sort(selection_.begin(), selection_.end());
}

bool Editor::clickPlace() {
  if (held_.empty() || !ghost_.found) return false;
  if (!ghost_.valid) {
    setStatus("Can't place here: " + ghost_.reason + ".");
    return false;
  }
  std::vector<PartInstance> parts = placedParts(held_, ghost_.offset);
  if (!moving_.empty()) {
    if (!run(MoveParts{parts, true}, "move")) return false;
    selection_ = moving_;
    dropHeld();
    return true;
  }
  for (PartInstance& p : parts) p.id = 0;
  return run(PlaceParts{parts, true}, "place");
}

void Editor::newScene() {
  dropHeld();
  std::vector<PartId> all;
  for (const PartInstance& p : scene().parts()) all.push_back(p.id);
  if (!all.empty() && !run(RemoveParts{all}, "clear")) return;
  selection_.clear();
  currentFile_.clear();
  dirty_ = false;
  setStatus("New build. (Ctrl+Z brings the old one back.)");
}

bool Editor::loadBlueprint(const std::string& path, bool undoable) {
  Blueprint bp;
  std::string err;
  if (!loadBlueprintFile(path, lib_, bp, err)) {
    setStatus("Can't open " + u8string(u8path(path).filename()) + ": " + err);
    return false;
  }
  dropHeld();
  std::vector<Command> cmds;
  std::vector<PartId> all;
  for (const PartInstance& p : scene().parts()) all.push_back(p.id);
  if (!all.empty()) cmds.push_back(RemoveParts{all});
  PlaceParts place;
  place.requireConnection = false;
  for (PartInstance p : bp.parts) {
    p.id = 0;
    place.parts.push_back(p);
  }
  if (!place.parts.empty()) cmds.push_back(place);
  if (!cmds.empty() && !run(std::move(cmds), "open the blueprint")) return false;
  if (!undoable) history_.clear();
  selection_.clear();
  currentFile_ = path;
  dirty_ = false;
  std::string msg = "Opened " + u8string(u8path(path).stem()) + " (" + std::to_string(bp.parts.size()) + " parts).";
  if (!bp.missing.empty())
    msg += " " + std::to_string(bp.missing.size()) + " parts from mods you don't have were left out.";
  setStatus(msg);
  return true;
}

bool Editor::saveTo(const std::string& path, bool quiet) {
  BlueprintMeta meta;
  meta.name = u8string(u8path(path).stem());
  meta.author = settings_.playerName;
  meta.category = "Builds";
  const std::time_t now = std::time(nullptr);
  char when[32];
  std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
  meta.created = when;
  Blueprint bp = blueprintFromScene(scene(), {}, meta);
  bp.game = updater_.currentVersion();
  std::string err;
  paths::ensureDir(u8string(u8path(path).parent_path()));
  if (!saveBlueprintFile(path, bp, lib_, err)) {
    setStatus("Can't save: " + err);
    return false;
  }
  if (!quiet) setStatus("Saved " + meta.name + ".");
  return true;
}

void Editor::autosave() {
  if (!autosaveDirty_) return;
  if (saveTo(u8string(u8path(paths_.blueprintDir) / "autosave.pbb"), true)) autosaveDirty_ = false;
}

void Editor::screenshot() {
  const fs::path dir = u8path(paths_.blueprintDir).parent_path() / "Screenshots";
  paths::ensureDir(u8string(dir));
  const std::time_t now = std::time(nullptr);
  char name[64];
  std::strftime(name, sizeof name, "PolyBrick %Y-%m-%d %H-%M-%S.png", std::localtime(&now));
  const std::string path = u8string(dir / name);
  TakeScreenshot(path.c_str());
  setStatus("Screenshot saved to " + path);
}

void Editor::shutdown() {
  autosave();
  if (settingsChanged_) {
    std::string err;
    saveSettings(paths_.settingsFile, settings_, err);
    settingsChanged_ = false;
  }
}

void Editor::buildWelcomeModel() {
  auto P = [&](const char* id) { return lib_.findPart(id); };
  auto C = [&](const char* id) {
    ColorIndex c = lib_.findColor(id);
    return c == kNone16 ? ColorIndex(0) : c;
  };
  const MaterialIndex clear = lib_.findMaterial("pb:abs_clear");
  struct Row {
    const char* part;
    IVec3 pos;
    int yaw;
    const char* color;
    bool clear;
  };
  const Row rows[] = {
      {"pb:plate_8x8", {0, 0, 0}, 0, "pb:sand", false},
      {"pb:brick_2x4", {10, 4, 10}, 0, "pb:signal_red", false},
      {"pb:brick_2x4", {10, 16, 20}, 0, "pb:sunflower", false},
      {"pb:brick_2x2", {10, 28, 30}, 0, "pb:lagoon", true},
      {"pb:brick_2x2", {50, 4, 50}, 0, "pb:cobalt", false},
      {"pb:slope_2x2", {50, 16, 50}, 0, "pb:chalk", false},
      {"pb:brick_1x4", {60, 4, 10}, 0, "pb:chalk", false},
      {"pb:brick_tall_1x2", {70, 4, 60}, 0, "pb:ember", false},
      {"pb:plate_2x4", {30, 4, 10}, 0, "pb:fern", false},
  };
  PlaceParts place;
  for (const Row& r : rows) {
    const PartIndex def = P(r.part);
    if (def == kNoPart) continue;
    const PartDef& d = lib_.part(def);
    MaterialIndex m = d.materials.empty() ? 0 : d.materials.front();
    if (r.clear && clear != kNone16 && std::find(d.materials.begin(), d.materials.end(), clear) != d.materials.end())
      m = clear;
    place.parts.push_back({0, def, 0, r.pos, Orientation::yaw(r.yaw), C(r.color), m, 0});
  }
  place.requireConnection = false;
  if (run(place, "build the welcome model")) history_.clear();
  dirty_ = false;
  // The orbit camera's view of it, for when you switch; you start on foot, in front of it.
  yaw_ = 0.75f;
  pitch_ = 0.5f;
  dist_ = 7.0f;
  target_ = {1.2f, 0.3f, 1.2f};
  if (!orbit_) setWalker({1.2, 0, -5.5}, 0, -0.2f, false);
}

// ---- Camera and input ---------------------------------------------------------------------------------------------

Vector2 Editor::cursor() const { return hasCursorOverride_ ? cursorOverride_ : GetMousePosition(); }

Camera3D Editor::camera() const {
  if (!orbit_) {
    const DVec3 e = walk_.eye(settings_.headBob), f = walk_.forward();
    return Camera3D{{float(e.x), float(e.y), float(e.z)}, {float(e.x + f.x), float(e.y + f.y), float(e.z + f.z)}, {0, 1, 0},
                    settings_.fov, CAMERA_PERSPECTIVE};
  }
  const Vector3 off{dist_ * std::cos(pitch_) * std::sin(yaw_), dist_ * std::sin(pitch_),
                    dist_ * std::cos(pitch_) * std::cos(yaw_)};
  return Camera3D{{target_.x + off.x, target_.y + off.y, target_.z + off.z}, target_, {0, 1, 0}, settings_.fov,
                  CAMERA_PERSPECTIVE};
}

void Editor::setCamera(float yaw, float pitch, float dist, Vector3 target) {
  orbit_ = true;
  yaw_ = yaw;
  pitch_ = pitch;
  dist_ = dist;
  target_ = target;
}

void Editor::setWalker(DVec3 feet, float yaw, float pitch, bool flying) {
  orbit_ = false;
  walk_.pos = feet;
  walk_.yaw = yaw;
  walk_.pitch = pitch;
  walk_.vel = {};
  walk_.setFlying(flying);
}

// Switching keeps the view where it is: the orbit camera starts at your eyes, circling what you look at; walking
// starts where the orbit camera was (flying, so you don't drop out of the sky).
void Editor::setOrbit(bool on) {
  if (on == orbit_) return;
  if (on) {
    const DVec3 e = walk_.eye(false), f = walk_.forward();
    DVec3 t{e.x + f.x * 8, e.y + f.y * 8, e.z + f.z * 8};
    if (hoverValid_) t = {hover_.point.x * kTickM, hover_.point.y * kTickM, hover_.point.z * kTickM};
    t.y = std::max(0.0, t.y);
    const DVec3 d{e.x - t.x, e.y - t.y, e.z - t.z};
    dist_ = std::clamp(float(std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z)), 1.5f, 300.0f);
    target_ = {float(t.x), float(t.y), float(t.z)};
    pitch_ = std::asin(std::clamp(float(d.y) / dist_, -1.0f, 1.0f));
    yaw_ = std::atan2(float(d.x), float(d.z));
    orbit_ = true;
  } else {
    const Camera3D c = camera();
    const DVec3 look{c.target.x - c.position.x, c.target.y - c.position.y, c.target.z - c.position.z};
    const double len = std::max(1e-6, std::sqrt(look.x * look.x + look.y * look.y + look.z * look.z));
    walk_.pos = {c.position.x, std::max(0.0, double(c.position.y) - Walker::kEyeHeight), c.position.z};
    walk_.yaw = float(std::atan2(look.x, look.z));
    walk_.pitch = float(std::asin(look.y / len));
    walk_.vel = {};
    walk_.setFlying(walk_.pos.y > 0.05);
    orbit_ = false;
  }
  setStatus(orbit_ ? "Orbit camera. " + actionKeys(settings_.controls, Act::OrbitView) + " to walk again."
                   : std::string(walk_.flying ? "Flying. " : "Walking. ") + actionKeys(settings_.controls, Act::Fly) +
                         " flies or lands; " + actionKeys(settings_.controls, Act::OrbitView) + " for the orbit camera.");
}

bool Editor::solidBox(DVec3 lo, DVec3 hi, double* top) const {
  bool hit = false;
  double t = -1e9;
  if (lo.y < 0) {  // the studded ground
    hit = true;
    t = 0;
  }
  const TickBox box{{std::int64_t(std::floor(lo.x / kTickM)), std::int64_t(std::floor(lo.y / kTickM)), std::int64_t(std::floor(lo.z / kTickM))},
                    {std::int64_t(std::ceil(hi.x / kTickM)), std::int64_t(std::ceil(hi.y / kTickM)), std::int64_t(std::ceil(hi.z / kTickM))}};
  for (const PartInstance& p : scene().parts()) {
    if (contains(moving_, p.id)) continue;
    const TickBox b = scene().worldBounds(p);
    if (b.min.x < box.max.x && box.min.x < b.max.x && b.min.y < box.max.y && box.min.y < b.max.y && b.min.z < box.max.z &&
        box.min.z < b.max.z) {
      hit = true;
      t = std::max(t, b.max.y * kTickM);
    }
  }
  if (hit && top) *top = t;
  return hit;
}

bool Editor::mouseCaptured() const {
  return !orbit_ && !freeMouse_ && !noInput_ && !hasCursorOverride_ && !showSettings_ && !showAbout_ && fileDialog_ == 0 &&
         IsWindowFocused();
}

void Editor::focusOn(const std::vector<PartId>& ids) {
  bool any = false;
  TickBox all{};
  for (PartId id : ids)
    if (const PartInstance* p = scene().find(id)) {
      const TickBox b = scene().worldBounds(*p);
      if (!any) all = b;
      all.min = {std::min(all.min.x, b.min.x), std::min(all.min.y, b.min.y), std::min(all.min.z, b.min.z)};
      all.max = {std::max(all.max.x, b.max.x), std::max(all.max.y, b.max.y), std::max(all.max.z, b.max.z)};
      any = true;
    }
  if (!any) return;
  target_ = toVec({(all.min.x + all.max.x) * 0.5, (all.min.y + all.max.y) * 0.5, (all.min.z + all.max.z) * 0.5});
  const IVec3 s = all.size();
  const float size = float(std::max({s.x, s.y, s.z})) * float(kTickM);
  dist_ = std::clamp(size * 2.2f + 1.0f, 1.5f, 300.0f);
}

void Editor::updateCamera(float dt, bool mouseFree, bool keysFree) {
  const Vector2 d = noInput_ ? Vector2{0, 0} : GetMouseDelta();
  if (!orbit_) {
    // Walking: the same body and keys as survival.
    if (mouseCaptured()) walk_.look(d.x, d.y, settings_.mouseSensitivity, settings_.invertY);
    WalkInput in;
    if (keysFree) in = pc_.walk();
    else pc_.resetToggles();
    walk_.step(in, dt, [this](DVec3 lo, DVec3 hi, double* top) { return solidBox(lo, hi, top); });
    return;
  }
  // Orbit camera: turn and slide with the mouse, zoom with the wheel; the walking keys slide it too.
  const float orbit = 0.006f * settings_.orbitSpeed;
  const Vector3 fwd{-std::sin(yaw_), 0, -std::cos(yaw_)}, right{std::cos(yaw_), 0, -std::sin(yaw_)};
  if (mouseFree && pc_.down(Act::OrbitSlide)) {
    const float k = dist_ * 0.0018f * settings_.panSpeed;
    target_.x += (-d.x * right.x + d.y * fwd.x) * k;
    target_.z += (-d.x * right.z + d.y * fwd.z) * k;
  } else if (mouseFree && pc_.down(Act::OrbitTurn)) {
    yaw_ -= d.x * orbit;
    pitch_ += d.y * orbit * (settings_.invertY ? -1.0f : 1.0f);
  }
  if (mouseFree) {
    const float wheel = pc_.wheel(Act::OrbitZoomIn) - pc_.wheel(Act::OrbitZoomOut);
    if (wheel != 0) dist_ *= std::pow(0.87f, wheel * settings_.zoomSpeed);
  }
  if (keysFree) {
    if (pc_.down(Act::OrbitZoomIn) && pc_.wheel(Act::OrbitZoomIn) == 0) dist_ *= std::pow(0.3f, dt * settings_.zoomSpeed);
    if (pc_.down(Act::OrbitZoomOut) && pc_.wheel(Act::OrbitZoomOut) == 0) dist_ *= std::pow(3.0f, dt * settings_.zoomSpeed);
    const WalkInput in = pc_.walk();
    const float speed = dist_ * 0.9f * settings_.panSpeed * dt * (in.sprint ? 2.5f : 1.0f);
    const float f = float(in.forward), s = -float(in.side);
    target_.x += (fwd.x * f + right.x * s) * speed;
    target_.z += (fwd.z * f + right.z * s) * speed;
    target_.y += ((in.jump ? 1.0f : 0.0f) - (in.sneak ? 1.0f : 0.0f)) * speed * 0.6f;
  }
  pitch_ = std::clamp(pitch_, -0.2f, 1.55f);
  dist_ = std::clamp(dist_, 0.8f, 400.0f);
  target_.y = std::clamp(target_.y, 0.0f, 200.0f);
  // Never let the camera sink under the ground: you'd see the world from below, with the ground gone.
  constexpr float kMinEyeY = 0.25f;
  if (target_.y + dist_ * std::sin(pitch_) < kMinEyeY) pitch_ = std::asin(std::clamp((kMinEyeY - target_.y) / dist_, -1.0f, 1.0f));
}

void Editor::updateHover() {
  hoverValid_ = false;
  Ray ray;
  if (mouseCaptured()) {  // walking: what the crosshair is on
    const Camera3D c = camera();
    const Vector3 f{c.target.x - c.position.x, c.target.y - c.position.y, c.target.z - c.position.z};
    ray = Ray{c.position, f};
  } else {
    ray = GetScreenToWorldRay(cursor(), camera());
  }
  const DVec3 o{ray.position.x / kTickM, ray.position.y / kTickM, ray.position.z / kTickM};
  const DVec3 dir{ray.direction.x, ray.direction.y, ray.direction.z};
  hoverValid_ = scene().raycast(o, dir, hover_, moving_);
  if (hoverValid_ && mouseCaptured() && hover_.t * kTickM > kReachM) hoverValid_ = false;
}

void Editor::update(float dt) {
  time_ += dt;
  if (statusTime_ > 0) statusTime_ -= dt;

  // Keep up with the server (other players' edits, in multiplayer).
  session_->server().poll();
  session_->client().poll();

  // Parts can vanish under us (undo, or someone else's edit): forget them.
  std::erase_if(selection_, [&](PartId id) { return scene().find(id) == nullptr; });
  if (!moving_.empty() && std::any_of(moving_.begin(), moving_.end(), [&](PartId id) { return !scene().find(id); }))
    dropHeld();

  // The controls on now: walking (or the orbit camera), editing, and building while you hold a part.
  pc_.setGroups({ActionGroup::OnFoot, ActionGroup::Editing});
  pc_.enable(ActionGroup::Building, !held_.empty());
  pc_.enable(ActionGroup::Orbit, orbit_);
  const ImGuiIO& io = ImGui::GetIO();
  const bool captured = mouseCaptured();
  if (!noInput_ && !hasCursorOverride_) {
    if (captured && !IsCursorHidden()) DisableCursor();
    if (!captured && IsCursorHidden()) EnableCursor();
  }
  const bool mouseFree = !noInput_ && (captured || !io.WantCaptureMouse || hasCursorOverride_);
  const bool keysFree = !noInput_ && !io.WantTextInput && !bindingInProgress();
  updateCamera(dt, mouseFree, keysFree);
  updateHover();
  if (!mouseFree && !boxSelecting_) hoverValid_ = false;

  if (!held_.empty() && hoverValid_) {
    PlacerOptions po;
    po.leadCycle = leadCycle_;
    po.ignore = moving_;
    ghost_ = findPlacement(scene(), held_, hover_, po);
  } else {
    ghost_ = {};
  }

  // Keys
  if (keysFree) {
    if (pc_.pressed(Act::Pause)) {
      if (!held_.empty()) dropHeld();
      else if (!selection_.empty()) selection_.clear();
      else if (!orbit_) freeMouse_ = !freeMouse_;  // the cursor, for the menus
    }
    if (pc_.pressed(Act::Undo)) undo();
    if (pc_.pressed(Act::Redo)) redo();
    if (pc_.pressed(Act::Copy)) copySelection();
    if (pc_.pressed(Act::Paste)) paste();
    if (pc_.pressed(Act::Cut)) {
      copySelection();
      deleteSelection();
    }
    if (pc_.pressed(Act::Duplicate)) {
      copySelection();
      paste();
    }
    if (pc_.pressed(Act::SelectAll)) selectAll();
    if (pc_.pressed(Act::FileSave)) {
      if (currentFile_.empty()) fileDialog_ = 2;
      else if (saveTo(currentFile_, false)) dirty_ = false;
    }
    if (pc_.pressed(Act::FileSaveAs)) fileDialog_ = 2;
    if (pc_.pressed(Act::FileOpen)) fileDialog_ = 1;
    if (pc_.pressed(Act::FileNew)) newScene();
    if (!held_.empty()) {
      auto turn = [&](Orientation t) {
        held_.turn(t);
        if (moving_.empty() && held_.parts.size() == 1) lastTurn_ = held_.parts[0].rot;
      };
      if (pc_.pressed(Act::TurnPart)) turn(Orientation::yaw(1));
      if (pc_.pressed(Act::TurnPartBack)) turn(Orientation::yaw(3));
      if (pc_.pressed(Act::TipPart)) turn(Orientation::about(Axis::X, 1));
      if (pc_.pressed(Act::TipPartSide)) turn(Orientation::about(Axis::Z, 1));
      if (pc_.pressed(Act::NextStud)) ++leadCycle_;
    }
    if (pc_.pressed(Act::Delete)) deleteSelection();
    if (pc_.pressed(Act::Grab)) grabSelection();
    if (pc_.pressed(Act::PickPart)) eyedropper();
    if (pc_.pressed(Act::OrbitFrame)) {
      if (!selection_.empty()) focusOn(selection_);
      else if (hoverValid_ && hover_.part != kGround) focusOn({hover_.part});
    }
    if (pc_.pressed(Act::OrbitView)) setOrbit(!orbit_);
    if (!orbit_ && pc_.pressed(Act::Fly)) {
      walk_.setFlying(!walk_.flying);
      setStatus(walk_.flying ? "Flying: " + actionKeys(settings_.controls, Act::Jump) + " rises, " +
                                   actionKeys(settings_.controls, Act::Sneak) + " sinks."
                             : "Walking.");
    }
    if (pc_.pressed(Act::Inventory)) {
      if (orbit_) showParts_ = !showParts_;
      else {
        freeMouse_ = !freeMouse_;
        if (freeMouse_) showParts_ = showPalette_ = true;
      }
    }
    if (pc_.pressed(Act::Help)) showHelp_ = !showHelp_;
    if (pc_.pressed(Act::Stats)) showStats_ = !showStats_;
    if (pc_.pressed(Act::HideHud)) hideUi_ = !hideUi_;
    if (pc_.pressed(Act::Screenshot)) screenshot();
  }

  // Mouse: place with Place the part; select with Work (click, or drag a box when the cursor is out).
  if (mouseFree && !held_.empty() && pc_.pressed(Act::PlacePart)) clickPlace();
  const bool selAdd = mouseFree && pc_.pressed(Act::AddSelect), selBuild = mouseFree && pc_.pressed(Act::SelectBuild),
             selOne = mouseFree && pc_.pressed(Act::Work);
  if (held_.empty() && (selAdd || selBuild || selOne)) {
    pressAct_ = selAdd ? Act::AddSelect : selBuild ? Act::SelectBuild : Act::Work;
    if (captured) {
      clickSelect(pressAct_);
    } else {
      pressedInView_ = true;
      pressPos_ = cursor();
    }
  }
  if (pressedInView_) {
    const Vector2 c = cursor();
    if (std::fabs(c.x - pressPos_.x) + std::fabs(c.y - pressPos_.y) > 6) boxSelecting_ = true;
    if (!IsMouseButtonDown(0) && !IsMouseButtonDown(1) && !IsMouseButtonDown(2)) {
      if (boxSelecting_) {
        if (pressAct_ == Act::Work) selection_.clear();
        const float x0 = std::min(c.x, pressPos_.x), x1 = std::max(c.x, pressPos_.x);
        const float y0 = std::min(c.y, pressPos_.y), y1 = std::max(c.y, pressPos_.y);
        const Camera3D cam = camera();
        for (const PartInstance& p : scene().parts()) {
          const TickBox b = scene().worldBounds(p);
          const Vector3 centre = toVec({(b.min.x + b.max.x) * 0.5, (b.min.y + b.max.y) * 0.5, (b.min.z + b.max.z) * 0.5});
          // Only what is in front of the camera.
          const Vector3 to{centre.x - cam.position.x, centre.y - cam.position.y, centre.z - cam.position.z};
          const Vector3 look{cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z};
          if (to.x * look.x + to.y * look.y + to.z * look.z <= 0) continue;
          const Vector2 sp = GetWorldToScreen(centre, cam);
          if (sp.x >= x0 && sp.x <= x1 && sp.y >= y0 && sp.y <= y1) insertSorted(selection_, p.id);
        }
      } else {
        clickSelect(pressAct_);
      }
      pressedInView_ = boxSelecting_ = false;
    }
  }

  // Autosave
  if (settings_.autosaveMinutes > 0) {
    autosaveTimer_ += dt;
    if (autosaveTimer_ >= float(settings_.autosaveMinutes) * 60.0f) {
      autosaveTimer_ = 0;
      autosave();
    }
  }
  if (WindowShouldClose()) quit_ = true;
}

// ---- Drawing --------------------------------------------------------------------------------------------------------

void Editor::draw() {
  ViewSettings view;
  view.detailDistance = settings_.detailDistance;
  view.viewDistance = settings_.viewDistance;
  view.studGrid = settings_.showStudGrid;
  const Camera3D cam = camera();
  // Sun shadows: round what you orbit, as far as you can see of it; walking, ahead of you as in survival.
  if (settings_.sunShadows > 0) {
    if (orbit_) {
      const float dx = cam.position.x - cam.target.x, dy = cam.position.y - cam.target.y, dz = cam.position.z - cam.target.z;
      const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
      view.shadowRadius = std::clamp(dist * (settings_.sunShadows == 2 ? 1.4f : 0.9f), 8.0f, 60.0f);
      view.shadowAtTarget = true;
    } else {
      view.shadowRadius = settings_.sunShadows == 2 ? 50.0f : 25.0f;
    }
  }
  r_.begin(cam, view);
  r_.drawGround(orbit_ ? target_ : Vector3{float(walk_.pos.x), 0, float(walk_.pos.z)});
  const PartId hoverPart = (hoverValid_ && held_.empty() && hover_.part != kGround) ? hover_.part : 0;
  r_.drawScene(scene(), moving_, selection_, hoverPart);
  for (PartId id : selection_)
    if (const PartInstance* p = scene().find(id)) r_.drawBoxOutline(scene().worldBounds(*p), Color{255, 200, 40, 255});

  // The ghost: green where it fits, red where it doesn't.
  if (!held_.empty() && ghost_.found) {
    const Color tint = ghost_.valid ? Color{90, 230, 120, 255} : Color{240, 70, 60, 255};
    const float pulse = 0.55f + 0.1f * std::sin(time_ * 6.0f);
    rlDisableDepthMask();
    for (const PartInstance& p : placedParts(held_, ghost_.offset)) r_.drawPart(p, pulse, 0.35f, tint);
    rlEnableDepthMask();
    TickBox b = held_.bounds(lib_);
    b.min = b.min + ghost_.offset;
    b.max = b.max + ghost_.offset;
    r_.drawBoxOutline(b, tint);
  }
  r_.end();

  rlImGuiBegin();
  ImGui::GetIO().FontGlobalScale = settings_.uiScale;
  if (!hideUi_) {
    drawMenu();
    if (showParts_) drawPartBrowser();
    if (showPalette_) drawPalette();
    drawStatusBar();
    drawHud();
  }
  drawFpsCorner(settings_, hideUi_ ? 8 : ImGui::GetFrameHeight() + 6);
  if (showHelp_) drawHelp();
  if (showSettings_) drawSettings();
  if (showAbout_) drawAbout();
  drawFileDialog();
  drawUpdateNotice();
  if (boxSelecting_) {
    const Vector2 c = cursor();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(pressPos_.x, pressPos_.y), ImVec2(c.x, c.y), IM_COL32(255, 200, 40, 40));
    dl->AddRect(ImVec2(pressPos_.x, pressPos_.y), ImVec2(c.x, c.y), IM_COL32(255, 200, 40, 200));
  }
  rlImGuiEnd();
}

void Editor::setStatus(std::string s) {
  status_ = std::move(s);
  statusTime_ = kStatusSeconds;
}

void Editor::drawMenu() {
  if (!ImGui::BeginMainMenuBar()) return;
  // Shortcuts as they're bound (Settings > Controls). The strings live until the next call.
  static std::string keyText[64];
  int used = 0;
  auto k = [&](Act a) -> const char* {
    keyText[used % 64] = actionKeys(settings_.controls, a);
    return keyText[used++ % 64].c_str();
  };
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("New", k(Act::FileNew))) newScene();
    if (ImGui::MenuItem("Open...", k(Act::FileOpen))) fileDialog_ = 1;
    if (ImGui::MenuItem("Save", k(Act::FileSave))) {
      if (currentFile_.empty()) fileDialog_ = 2;
      else if (saveTo(currentFile_, false)) dirty_ = false;
    }
    if (ImGui::MenuItem("Save as...", k(Act::FileSaveAs))) fileDialog_ = 2;
    ImGui::Separator();
    if (ImGui::MenuItem("Open the blueprints folder")) {
      paths::ensureDir(paths_.blueprintDir);
      OpenURL(paths_.blueprintDir.c_str());
    }
    if (ImGui::MenuItem("Screenshot", k(Act::Screenshot))) screenshot();
    ImGui::Separator();
    if (ImGui::MenuItem("Exit to main menu")) exitToMenu_ = true;
    if (ImGui::MenuItem("Quit", "Alt+F4")) quit_ = true;
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Edit")) {
    if (ImGui::MenuItem("Undo", k(Act::Undo), false, history_.canUndo())) undo();
    if (ImGui::MenuItem("Redo", k(Act::Redo), false, history_.canRedo())) redo();
    ImGui::Separator();
    const bool sel = !selection_.empty();
    if (ImGui::MenuItem("Cut", k(Act::Cut), false, sel)) {
      copySelection();
      deleteSelection();
    }
    if (ImGui::MenuItem("Copy", k(Act::Copy), false, sel)) copySelection();
    if (ImGui::MenuItem("Paste", k(Act::Paste), false, !clipboard_.empty())) paste();
    if (ImGui::MenuItem("Duplicate", k(Act::Duplicate), false, sel)) {
      copySelection();
      paste();
    }
    if (ImGui::MenuItem("Move", k(Act::Grab), false, sel)) grabSelection();
    if (ImGui::MenuItem("Delete", k(Act::Delete), false, sel)) deleteSelection();
    ImGui::Separator();
    if (ImGui::MenuItem("Select all", k(Act::SelectAll))) selectAll();
    if (ImGui::MenuItem("Select nothing", "Esc", false, sel)) selection_.clear();
    ImGui::Separator();
    if (ImGui::MenuItem("Settings...")) showSettings_ = true;
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("View")) {
    ImGui::MenuItem("Parts", nullptr, &showParts_);
    ImGui::MenuItem("Colours", nullptr, &showPalette_);
    ImGui::MenuItem("Stats", k(Act::Stats), &showStats_);
    if (ImGui::MenuItem("Studded ground", nullptr, &settings_.showStudGrid)) settingsChanged_ = true;
    if (ImGui::MenuItem("Orbit camera", k(Act::OrbitView), orbit_)) setOrbit(!orbit_);
    if (ImGui::MenuItem("Fly", k(Act::Fly), walk_.flying, !orbit_)) walk_.setFlying(!walk_.flying);
    if (ImGui::MenuItem("Focus on selection", k(Act::OrbitFrame), false, !selection_.empty())) {
      setOrbit(true);
      focusOn(selection_);
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Multiplayer")) {
    ImGui::MenuItem("Host a game", nullptr, false, false);
    ImGui::MenuItem("Join a game", nullptr, false, false);
    ImGui::Separator();
    ImGui::TextDisabled("Coming in a later update. Building already runs");
    ImGui::TextDisabled("through a local server, the way multiplayer will.");
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Help")) {
    if (ImGui::MenuItem("Controls", k(Act::Help))) showHelp_ = true;
    const bool canCheck = updater_.state() != Updater::State::Managed;
    if (ImGui::MenuItem("Check for updates", nullptr, false, canCheck)) {
      updateNoticeClosed_ = false;
      updater_.checkAsync();
    }
    if (ImGui::MenuItem("About PolyBrick")) showAbout_ = true;
    ImGui::EndMenu();
  }
  // Right side: file name and unsaved marker.
  const std::string title = (currentFile_.empty() ? std::string("Untitled") : u8string(u8path(currentFile_).stem())) +
                            (dirty_ ? " *" : "");
  ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(title.c_str()).x - 16);
  ImGui::TextDisabled("%s", title.c_str());
  ImGui::EndMainMenuBar();
}

void Editor::drawPartBrowser() {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float top = ImGui::GetFrameHeight();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 8, vp->Pos.y + top + 8), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(250 * settings_.uiScale, vp->Size.y * 0.62f), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Parts", &showParts_)) {
    ImGui::End();
    return;
  }
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##search", "Search parts", search_, sizeof search_);
  const auto& cats = lib_.categories();
  std::vector<const char*> names{"All"};
  for (const std::string& c : cats) names.push_back(c.c_str());
  ImGui::SetNextItemWidth(-1);
  ImGui::Combo("##category", &category_, names.data(), int(names.size()));
  ImGui::Separator();
  ImGui::BeginChild("list");
  for (std::size_t i = 0; i < lib_.partCount(); ++i) {
    const PartDef& d = lib_.part(PartIndex(i));
    if (category_ > 0 && d.category != cats[std::size_t(category_ - 1)]) continue;
    if (!matches(d, search_)) continue;
    const bool sel = browserPart_ == PartIndex(i) && !held_.empty();
    if (ImGui::Selectable(d.name.c_str(), sel)) {
      if (sel) dropHeld();
      else holdNewPart(PartIndex(i));
    }
  }
  ImGui::EndChild();
  ImGui::End();
}

void Editor::drawPalette() {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float top = ImGui::GetFrameHeight();
  const float w = 232 * settings_.uiScale;
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 8, vp->Pos.y + top + 8), ImGuiCond_FirstUseEver, ImVec2(1, 0));
  (void)w;
  if (!ImGui::Begin("Colours", &showPalette_, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  const float sz = 22 * settings_.uiScale;
  for (std::size_t i = 0; i < lib_.colorCount(); ++i) {
    const ColorDef& c = lib_.color(ColorIndex(i));
    if (i % 8 != 0) ImGui::SameLine();
    ImGui::PushID(int(i));
    const bool current = color_ == ColorIndex(i);
    if (current) ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 3.0f);
    if (ImGui::ColorButton(c.name.c_str(), imColor(c), ImGuiColorEditFlags_NoTooltip, ImVec2(sz, sz))) {
      color_ = ColorIndex(i);
      if (moving_.empty())
        for (PartInstance& p : held_.parts) p.color = color_;
      if (held_.empty()) paintSelection(color_);
    }
    if (current) ImGui::PopStyleVar();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", c.name.c_str());
    ImGui::PopID();
  }
  ImGui::Text("%s", lib_.color(color_).name.c_str());
  const MaterialIndex clear = lib_.findMaterial("pb:abs_clear");
  if (clear != kNone16) {
    bool see = material_ == clear;
    if (ImGui::Checkbox("See-through", &see)) {
      material_ = see ? clear : MaterialIndex(0);
      if (moving_.empty())
        for (PartInstance& p : held_.parts) {
          const PartDef& d = lib_.part(p.def);
          if (std::find(d.materials.begin(), d.materials.end(), material_) != d.materials.end()) p.material = material_;
        }
    }
  }
  if (!selection_.empty() && held_.empty()) ImGui::TextDisabled("Click a colour to paint the selection.");
  ImGui::End();
}

void Editor::drawHud() {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const bool captured = mouseCaptured();
  const ImGuiViewport* vp0 = ImGui::GetMainViewport();
  const Vector2 c = captured ? Vector2{vp0->Pos.x + vp0->Size.x * 0.5f, vp0->Pos.y + vp0->Size.y * 0.5f} : cursor();
  // Walking: a crosshair (Settings > Interface).
  if (captured && settings_.showCrosshair) {
    const CrosshairColour& cc = kCrosshairColours[settings_.crosshairColour];
    const float k = 8 * settings_.uiScale * settings_.crosshairSize, w = std::max(1.5f, 2 * settings_.crosshairSize);
    dl->AddLine(ImVec2(c.x - k, c.y + 1), ImVec2(c.x + k, c.y + 1), IM_COL32(0, 0, 0, 90), w);
    dl->AddLine(ImVec2(c.x + 1, c.y - k), ImVec2(c.x + 1, c.y + k), IM_COL32(0, 0, 0, 90), w);
    dl->AddLine(ImVec2(c.x - k, c.y), ImVec2(c.x + k, c.y), IM_COL32(cc.r, cc.g, cc.b, 210), w);
    dl->AddLine(ImVec2(c.x, c.y - k), ImVec2(c.x, c.y + k), IM_COL32(cc.r, cc.g, cc.b, 210), w);
  }
  if (!held_.empty() && ghost_.found && !ghost_.valid && !ghost_.reason.empty()) {
    const std::string why = "Can't place: " + ghost_.reason;
    dl->AddText(ImVec2(c.x + 18, c.y + 14), IM_COL32(0, 0, 0, 160), why.c_str());
    dl->AddText(ImVec2(c.x + 17, c.y + 13), IM_COL32(255, 110, 100, 255), why.c_str());
  }
  // A hint line at the top centre, with the keys as they're bound.
  const Bindings& kb = settings_.controls;
  auto k = [&](Act a) { return actionKeys(kb, a); };
  std::string hint;
  if (!moving_.empty()) {
    hint = "Moving " + std::to_string(moving_.size()) + " parts   " + k(Act::PlacePart) + ": put down   " + k(Act::TurnPart) +
           ": turn   " + k(Act::TipPart) + ": tip   " + k(Act::NextStud) + ": other stud   Esc: cancel";
  } else if (!held_.empty()) {
    const std::string what = held_.parts.size() == 1 ? lib_.part(held_.parts[0].def).name
                                                    : std::to_string(held_.parts.size()) + " parts";
    hint = what + "   " + k(Act::PlacePart) + ": place   " + k(Act::TurnPart) + ": turn   " + k(Act::TipPart) + ": tip   " +
           k(Act::NextStud) + ": other stud   Esc: put away";
  } else if (!selection_.empty()) {
    hint = std::to_string(selection_.size()) + " selected   " + k(Act::Grab) + ": move   " + k(Act::Delete) + ": delete   " +
           k(Act::Duplicate) + ": duplicate   Click a colour to paint";
  } else if (orbit_) {
    hint = "Orbit camera   " + k(Act::OrbitTurn) + " drag: turn   " + k(Act::OrbitSlide) + " drag: slide   " +
           k(Act::OrbitView) + ": walk   F1: controls";
  } else if (captured) {
    hint = k(Act::Inventory) + ": pick a part   " + k(Act::Work) + ": select   " + k(Act::Fly) + ": fly   " +
           k(Act::OrbitView) + ": orbit camera   F1: controls";
  } else {
    hint = "Pick a part on the left   " + k(Act::Inventory) + " or Esc: back to walking   F1: controls";
  }
  const ImVec2 ts = ImGui::CalcTextSize(hint.c_str());
  const ImGuiViewport* vp = vp0;
  const ImVec2 at(vp->Pos.x + (vp->Size.x - ts.x) * 0.5f, vp->Pos.y + ImGui::GetFrameHeight() + 10);
  dl->AddRectFilled(ImVec2(at.x - 10, at.y - 5), ImVec2(at.x + ts.x + 10, at.y + ts.y + 5), IM_COL32(20, 24, 32, 170), 6);
  dl->AddText(at, IM_COL32(235, 238, 245, 255), hint.c_str());

  if (showStats_) {
    char buf[256];
    std::snprintf(buf, sizeof buf, "%d fps\n%zu parts, %zu connections\n%zu draws, %zu triangles\nundo %zu / redo %zu",
                  GetFPS(), scene().partCount(), scene().connectionCount(), r_.drawCalls(), r_.triangles(),
                  history_.undoCount(), history_.redoCount());
    dl->AddText(ImVec2(vp->Pos.x + vp->Size.x - 250, vp->Pos.y + vp->Size.y - 110), IM_COL32(20, 20, 20, 255), buf);
  }
}

void Editor::drawStatusBar() {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const float h = ImGui::GetFrameHeight() + 6;
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + vp->Size.y - h));
  ImGui::SetNextWindowSize(ImVec2(vp->Size.x, h));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 3));
  ImGui::Begin("##status", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus);
  if (statusTime_ > 0) ImGui::TextUnformatted(status_.c_str());
  else if (hoverValid_ && hover_.part != kGround && held_.empty()) {
    if (const PartInstance* p = scene().find(hover_.part))
      ImGui::Text("%s, %s", lib_.part(p->def).name.c_str(), lib_.color(p->color).name.c_str());
  } else
    ImGui::TextDisabled("Ready");
  char right[128];
  std::snprintf(right, sizeof right, "%zu parts   %zu selected   v%s", scene().partCount(), selection_.size(),
                updater_.currentVersion().c_str());
  ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(right).x - 12);
  ImGui::TextDisabled("%s", right);
  ImGui::End();
  ImGui::PopStyleVar();
}

void Editor::drawHelp() {
  // Creative uses the same keys as survival; survival's own (workstations, the hotbar) aren't listed.
  auto creative = [](Act a) {
    return !(a == Act::UseItem || a == Act::Interact || a == Act::CallPets || a == Act::BuildMode || a == Act::TurnStation || a == Act::NextItem ||
             a == Act::PrevItem || (a >= Act::Slot1 && a <= Act::Slot9));
  };
  if (drawControlsHelp(settings_, &showHelp_,
                       {ActionGroup::General, ActionGroup::OnFoot, ActionGroup::Building, ActionGroup::Orbit, ActionGroup::Editing},
                       creative, "Click a part in the browser to hold it; click a colour to paint the selection or the held part. "
                                 "Drag on empty space (with the cursor out) to select with a box."))
    showSettings_ = true;
}

void Editor::drawSettings() {
  std::string err;
  if (!drawSettingsWindow(settings_, &showSettings_, settingsChanged_, updater_, paths_.settingsFile, err))
    setStatus("Can't save settings: " + err);
}

std::vector<std::string> Editor::listBlueprints() const {
  std::vector<std::pair<fs::file_time_type, std::string>> found;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(u8path(paths_.blueprintDir), ec)) {
    if (!e.is_regular_file(ec) || e.path().extension() != kBlueprintExt) continue;
    found.push_back({e.last_write_time(ec), u8string(e.path())});
  }
  std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first > b.first; });
  std::vector<std::string> out;
  for (auto& f : found) out.push_back(f.second);
  return out;
}

void Editor::drawFileDialog() {
  static const char* kOpen = "Open a blueprint";
  static const char* kSave = "Save the build";
  if (fileDialog_ == 1 && !ImGui::IsPopupOpen(kOpen)) ImGui::OpenPopup(kOpen);
  if (fileDialog_ == 2 && !ImGui::IsPopupOpen(kSave)) {
    if (!currentFile_.empty())
      std::snprintf(fileName_, sizeof fileName_, "%s", u8string(u8path(currentFile_).stem()).c_str());
    ImGui::OpenPopup(kSave);
  }
  const ImVec2 size(460 * settings_.uiScale, 380 * settings_.uiScale);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Appearing,
                          ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
  static std::string chosen;
  if (ImGui::BeginPopupModal(kOpen, nullptr)) {
    const std::vector<std::string> files = listBlueprints();
    ImGui::TextDisabled("%s", paths_.blueprintDir.c_str());
    ImGui::BeginChild("files", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.4f), true);
    if (files.empty()) ImGui::TextDisabled("No saved builds yet.");
    for (const std::string& f : files) {
      const std::string name = u8string(u8path(f).stem());
      if (ImGui::Selectable(name.c_str(), chosen == f, ImGuiSelectableFlags_AllowDoubleClick)) {
        chosen = f;
        if (ImGui::IsMouseDoubleClicked(0)) {
          loadBlueprint(f, true);
          fileDialog_ = 0;
          ImGui::CloseCurrentPopup();
        }
      }
    }
    ImGui::EndChild();
    const bool has = !chosen.empty();
    if (!has) ImGui::BeginDisabled();
    if (ImGui::Button("Open")) {
      loadBlueprint(chosen, true);
      fileDialog_ = 0;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Place a copy")) {
      Blueprint bp;
      std::string err;
      if (loadBlueprintFile(chosen, lib_, bp, err) && !bp.parts.empty()) {
        dropHeld();
        for (PartInstance p : bp.parts) {
          p.id = 0;
          held_.parts.push_back(p);
        }
        held_.normalize(lib_);
        setStatus("Holding " + std::to_string(held_.parts.size()) + " parts from " +
                  u8string(u8path(chosen).stem()) + ". Click to place.");
      } else {
        setStatus("Can't read that blueprint: " + (err.empty() ? std::string("it is empty") : err));
      }
      fileDialog_ = 0;
      ImGui::CloseCurrentPopup();
    }
    if (!has) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
      fileDialog_ = 0;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Appearing,
                          ImVec2(0.5f, 0.5f));
  if (ImGui::BeginPopupModal(kSave, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("Name");
    ImGui::SetNextItemWidth(320 * settings_.uiScale);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##name", fileName_, sizeof fileName_, ImGuiInputTextFlags_EnterReturnsTrue);
    // Keep names safe as file names.
    std::string clean;
    for (char ch : std::string(fileName_))
      if (!std::strchr("<>:\"/\\|?*", ch) && static_cast<unsigned char>(ch) >= 32) clean += ch;
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.')) clean.pop_back();
    const std::string path = clean.empty() ? std::string() : u8string(u8path(paths_.blueprintDir) / u8path(clean + kBlueprintExt));
    std::error_code ec;
    if (!path.empty() && fs::exists(u8path(path), ec)) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "This replaces the saved build with that name.");
    ImGui::TextDisabled("Saved in %s", paths_.blueprintDir.c_str());
    if (clean.empty()) ImGui::BeginDisabled();
    if ((ImGui::Button("Save") || enter) && !clean.empty()) {
      if (saveTo(path, false)) {
        currentFile_ = path;
        dirty_ = false;
      }
      fileDialog_ = 0;
      ImGui::CloseCurrentPopup();
    }
    if (clean.empty()) ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
      fileDialog_ = 0;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

void Editor::drawUpdateNotice() {
  using S = Updater::State;
  const S st = updater_.state();
  if (updateNoticeClosed_ || (st != S::Available && st != S::Downloading && st != S::Ready)) {
    // A failed check the player asked for goes to the status line once.
    static S last = S::Idle;
    if (st != last && (st == S::Failed || st == S::UpToDate) && last == S::Checking) setStatus(updater_.message());
    last = st;
    return;
  }
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 12, vp->Pos.y + vp->Size.y - 48), ImGuiCond_Always,
                          ImVec2(1, 1));
  ImGui::Begin("Update", nullptr,
               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoMove);
  ImGui::TextUnformatted(updater_.message().c_str());
  const ReleaseInfo info = updater_.latest();
  if (st == S::Available) {
    if (ImGui::Button("Download")) updater_.downloadAsync();
    ImGui::SameLine();
    if (!info.pageUrl.empty() && ImGui::Button("What's new")) OpenURL(info.pageUrl.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Later")) updateNoticeClosed_ = true;
  } else if (st == S::Downloading) {
    ImGui::ProgressBar(updater_.progress(), ImVec2(260, 0));
  } else if (st == S::Ready) {
    if (ImGui::Button("Restart and update")) {
      autosave();
      if (updater_.installAndRestart()) quit_ = true;
      else setStatus(updater_.message());
    }
    ImGui::SameLine();
    if (ImGui::Button("Later")) updateNoticeClosed_ = true;
  }
  ImGui::End();
}

void Editor::drawAbout() {
  if (!ImGui::Begin("About PolyBrick", &showAbout_, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  ImGui::Text("PolyBrick %s", updater_.currentVersion().c_str());
  ImGui::TextDisabled("Build. Explore. Engineer.");
  ImGui::Separator();
  ImGui::Text("By OAB Foundry, on the Foundry engine.");
  ImGui::Text("Early test build: the building editor (Phase 1).");
  ImGui::Spacing();
  ImGui::Text("Updates: %s", updater_.message().empty() ? "not checked yet" : updater_.message().c_str());
  ImGui::Text("Your builds: %s", paths_.blueprintDir.c_str());
  ImGui::Text("Settings: %s", paths_.settingsFile.c_str());
  ImGui::Spacing();
  if (ImGui::Button("Releases page"))
    OpenURL((std::string("https://github.com/") + kReleaseRepo + "/releases").c_str());
  ImGui::End();
}

}  // namespace pb
