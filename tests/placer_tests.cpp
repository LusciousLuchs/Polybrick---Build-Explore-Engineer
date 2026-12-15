// Tests for snapping held parts (src/editor/Placer) and for settings files. Run from the repository root.
#include <cstdio>
#include <filesystem>
#include <string>

#include "TestMain.hpp"
#include "app/Settings.hpp"
#include "game/Walker.hpp"

#include <algorithm>
#include <set>
#include "app/Updater.hpp"
#include "editor/Placer.hpp"

using namespace pb;

static PartLibrary g_lib;

static HeldGroup hold(const char* part, Orientation rot = {}) {
  HeldGroup g;
  g.parts.push_back({0, g_lib.findPart(part), 0, {0, 0, 0}, rot, 0, 0, 0});
  g.normalize(g_lib);
  return g;
}

static RayHit groundAt(double x, double z) {
  RayHit h;
  h.part = kGround;
  h.point = {x, 0, z};
  h.face = Dir::PosY;
  return h;
}

static bool placeAt(Scene& s, const HeldGroup& g, const RayHit& h, PlacementTry* out = nullptr) {
  PlacementTry t = findPlacement(s, g, h, {});
  if (out) *out = t;
  if (!t.valid) return false;
  for (PartInstance p : placedParts(g, t.offset)) {
    p.id = s.allocateId();
    if (!s.addPart(p, {})) return false;
  }
  return true;
}

static void testGroundAndStacking() {
  Scene s(g_lib);
  HeldGroup b = hold("pb:brick_2x4");
  PlacementTry t;
  CHECK(placeAt(s, b, groundAt(42, 37), &t));
  CHECK(s.partCount() == 1);
  const PartInstance first = s.parts()[0];
  CHECK(first.pos.y == 0);
  // The brick lands under the mouse: the point is inside its footprint.
  const TickBox fb = s.worldBounds(first);
  CHECK(fb.min.x <= 42 && 42 <= fb.max.x && fb.min.z <= 37 && 37 <= fb.max.z);
  CHECK(fb.min.x % 10 == 0 && fb.min.z % 10 == 0);  // on the stud grid

  // Pointing at its top face stacks a plate on it.
  RayHit top;
  top.part = first.id;
  top.point = {double(fb.min.x + 5), double(fb.max.y), double(fb.min.z + 5)};
  top.face = Dir::PosY;
  HeldGroup plate = hold("pb:plate_1x2");
  CHECK(placeAt(s, plate, top));
  CHECK(s.partCount() == 2);
  CHECK(s.parts()[1].pos.y == fb.max.y);
  CHECK(!s.connectionsOf(s.parts()[1].id).empty());

  // Pointing under it hangs a brick below (its studs into the anti-studs), even though the ground is right there.
  // The brick above is on the ground, so there is no room: the placer must say why rather than place it.
  RayHit under = top;
  under.point.y = 0;
  under.face = Dir::NegY;
  PlacementTry ut = findPlacement(s, hold("pb:brick_1x1"), under, {});
  CHECK(!ut.valid || ut.offset.y >= 0);
}

static void testTurnAndLeadCycle() {
  Scene s(g_lib);
  HeldGroup b = hold("pb:brick_1x4");
  b.turn(Orientation::yaw(1));
  b.normalize(g_lib);
  const TickBox gb = b.bounds(g_lib);
  CHECK(gb.size().x == 40 && gb.size().z == 10);  // 1 x 4 runs along Z; a quarter turn lays it along X
  PlacerOptions o;
  PlacementTry t0 = findPlacement(s, b, groundAt(5, 5), o);
  o.leadCycle = 1;
  PlacementTry t1 = findPlacement(s, b, groundAt(5, 5), o);
  CHECK(t0.valid && t1.valid);
  CHECK(t0.leadsForDir == 4);
  CHECK(!(t0.offset == t1.offset));  // Tab moves which stud of the brick sits under the mouse
}

static void testBlockedAndGroups() {
  Scene s(g_lib);
  HeldGroup b = hold("pb:brick_2x2");
  CHECK(placeAt(s, b, groundAt(5, 5)));
  const TickBox fb = s.worldBounds(s.parts()[0]);
  // A second brick at the same ground spot can't overlap: the placer finds the next free spot instead.
  PlacementTry t;
  CHECK(placeAt(s, b, groundAt(5, 5), &t));
  CHECK(s.partCount() == 2);
  const TickBox sb = s.worldBounds(s.parts()[1]);
  CHECK(sb.min.y == fb.max.y || sb.min.x >= fb.max.x || sb.max.x <= fb.min.x || sb.min.z >= fb.max.z ||
        sb.max.z <= fb.min.z);

  // A group (copied from the scene) moves as one.
  HeldGroup g;
  g.parts = s.parts();
  for (auto& p : g.parts) p.id = 0;
  g.normalize(g_lib);
  CHECK(g.connectors(g_lib).size() > 0);
  CHECK(placeAt(s, g, groundAt(205, 205)));
  CHECK(s.partCount() == 4);

  // Moving parts: ignoring them lets the group go where it already is.
  std::vector<PartId> moving{s.parts()[2].id, s.parts()[3].id};
  HeldGroup m;
  for (PartId id : moving)
    if (const PartInstance* p = s.find(id)) m.parts.push_back(*p);
  CHECK(m.parts.size() == 2);
  PlacerOptions mo;
  mo.ignore = moving;
  CHECK(checkGroup(s, m, {0, 0, 0}, mo, nullptr));
  CHECK(!checkGroup(s, m, {0, 0, 0}, {}, nullptr));
}

static void testSettings() {
  namespace fs = std::filesystem;
  const std::string path = (fs::temp_directory_path() / "pb_settings_test" / "settings.json").string();
  fs::remove_all(fs::path(path).parent_path());
  Settings s;
  std::string err;
  CHECK(loadSettings(path, s, err));  // missing file: defaults
  CHECK(s.fov == Settings{}.fov);
  s.fov = 70;
  s.invertY = true;
  s.bloodEffects = "off";
  s.playerName = "Builder";
  s.autosaveMinutes = 5;
  s.graphicsApi = "d3d11";
  CHECK(s.sunShadows == 2);  // long sun shadows by default
  s.sunShadows = 1;
  CHECK(saveSettings(path, s, err));
  Settings r;
  CHECK(loadSettings(path, r, err));
  CHECK(r.fov == 70 && r.invertY && r.bloodEffects == "off" && r.playerName == "Builder" && r.autosaveMinutes == 5 &&
        r.graphicsApi == "d3d11" && r.sunShadows == 1);
  // Out-of-range values are pulled back into range.
  {
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fputs("{\"fov\": 900, \"bloodEffects\": \"lots\", \"windowWidth\": 10, \"graphicsApi\": \"glide\", \"sunShadows\": 7}", f);
    std::fclose(f);
  }
  CHECK(loadSettings(path, r, err));
  CHECK(r.fov == 100 && r.bloodEffects == "stylized" && r.windowWidth == 800 && r.graphicsApi == "auto" && r.sunShadows == 2);
  // A damaged file: defaults and an error.
  {
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fputs("{not json", f);
    std::fclose(f);
  }
  CHECK(!loadSettings(path, r, err));
  CHECK(r.fov == Settings{}.fov);
}

static void testControls() {
  // The table is in Act order, with unique ids that resolve back.
  std::set<std::string> ids;
  for (int i = 0; i < kActionCount; ++i) {
    const ActionInfo& a = actionInfo(Act(i));
    CHECK(int(a.act) == i);
    CHECK(ids.insert(a.id).second);
    CHECK(findAction(a.id) == &a);
    CHECK(a.name[0] != 0);
  }
  CHECK(findAction("nope") == nullptr);

  // The defaults don't clash, and every default reads back from its text.
  const Bindings d;
  for (int i = 0; i < kActionCount; ++i)
    for (const InputBind& b : d[Act(i)]) {
      const std::vector<Act> c = clashes(d, Act(i), b);
      if (!c.empty()) std::printf("  default clash: %s with %s\n", actionInfo(Act(i)).name, actionInfo(c[0]).name);
      CHECK(c.empty());
      InputBind back;
      CHECK(parseBind(bindText(b), back));
      CHECK(back == b);
    }
  CHECK(d.isDefault(Act::Jump));

  // Text forms.
  CHECK(bindText(d[Act::FileSaveAs][0]) == "Ctrl+Shift+S");
  CHECK(bindText(d[Act::Sprint][0]) == "Left Shift");
  CHECK(bindText(d[Act::Work][0]) == "Mouse Left");
  CHECK(bindText(d[Act::NextItem][0]) == "Wheel Down");
  InputBind b;
  CHECK(parseBind("ctrl + page up", b) && b == InputBind::key(keys::PageUp, InputBind::Ctrl));
  CHECK(parseBind("Num 5", b) && b == InputBind::key(325));
  CHECK(parseBind("", b) && b.empty());
  CHECK(!parseBind("Hyper+Q", b));
  CHECK(!parseBind("Banana", b));
  CHECK(actionKeys(d, Act::Sneak) == "Left Ctrl / C");

  // Clashes: Jump on J clashes with nothing, on E with Open / drink.
  Bindings bs;
  CHECK(clashes(bs, Act::Jump, InputBind::key(keys::letter('J'))).empty());
  CHECK(clashes(bs, Act::Jump, InputBind::key(keys::letter('E'))) == std::vector<Act>{Act::Interact});
  // Building takes over On foot keys that don't stay on in building mode (Tab: inventory / next stud) ...
  CHECK(clashes(bs, Act::NextStud, InputBind::key(keys::Tab)).empty());
  // ... but not the ones that do (Space: jump).
  CHECK(clashes(bs, Act::NextStud, InputBind::key(keys::Space)) == std::vector<Act>{Act::Jump});
  // The orbit camera's wheel zoom takes over the hotbar's wheel, but not walking keys.
  CHECK(clashes(bs, Act::OrbitZoomIn, InputBind::wheel(true)).empty());
  CHECK(clashes(bs, Act::OrbitFrame, InputBind::key(keys::letter('W'))) == std::vector<Act>{Act::Forward});
  // Editing meets walking and building (creative has all three at once).
  CHECK(clashes(bs, Act::Grab, InputBind::key(keys::letter('R'))) == (std::vector<Act>{Act::TurnStation, Act::TurnPart}));
  // General keys clash everywhere; vehicles and walking don't meet.
  CHECK(clashes(bs, Act::Horn, InputBind::key(keys::F3)) == std::vector<Act>{Act::Stats});
  CHECK(clashes(bs, Act::Horn, InputBind::key(keys::letter('B'))).empty());
  CHECK(groupsOverlap(ActionGroup::OnFoot, ActionGroup::Building) && !groupsOverlap(ActionGroup::Vehicle, ActionGroup::Editing));

  // Search: words of the name, group or section, or whole key names.
  auto found = [&](const char* q) {
    std::vector<Act> out;
    for (int i = 0; i < kActionCount; ++i)
      if (actionMatches(bs, Act(i), q)) out.push_back(Act(i));
    return out;
  };
  CHECK(found("jump") == std::vector<Act>{Act::Jump});
  CHECK((found("vehicle steer") == std::vector<Act>{Act::SteerLeft, Act::SteerRight}));
  CHECK((found("STEER") == std::vector<Act>{Act::SteerLeft, Act::SteerRight}));
  {
    const std::vector<Act> sh = found("shift");
    CHECK(std::find(sh.begin(), sh.end(), Act::Sprint) != sh.end());
    CHECK(std::find(sh.begin(), sh.end(), Act::Boost) != sh.end());
    CHECK(std::find(sh.begin(), sh.end(), Act::FileSaveAs) != sh.end());
    CHECK(std::find(sh.begin(), sh.end(), Act::Jump) == sh.end());
  }
  CHECK(found("  ").size() == std::size_t(kActionCount));
  CHECK(found("zzzz").empty());

  // Reset.
  bs[Act::Jump] = {InputBind::key(keys::letter('J')), {}};
  CHECK(!bs.isDefault(Act::Jump));
  bs.resetGroup(ActionGroup::OnFoot);
  CHECK(bs == Bindings{});

  // Saved and loaded: only changed bindings are written; bad entries are skipped.
  namespace fs = std::filesystem;
  const std::string path = (fs::temp_directory_path() / "pb_controls_test" / "settings.json").string();
  fs::remove_all(fs::path(path).parent_path());
  Settings s;
  s.controls[Act::Jump] = {InputBind::key(keys::letter('J')), InputBind::mouse(2)};
  s.controls[Act::Undo] = {InputBind::key(keys::letter('U'), InputBind::Ctrl | InputBind::Alt), {}};
  s.sprintToggle = true;
  s.crosshairColour = 3;
  std::string err;
  CHECK(changedBindings(s.controls).size() == 2);
  CHECK(saveSettings(path, s, err));
  Settings r;
  CHECK(loadSettings(path, r, err));
  CHECK(r.controls == s.controls && r.sprintToggle && r.crosshairColour == 3);
  {
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fputs("{\"controls\": {\"foot.jump\": [\"K\", \"\"], \"foot.sprint\": [\"Banana\", \"\"], \"no.such\": [\"A\", \"\"],"
               " \"general.pause\": [\"P\", \"\"], \"foot.work\": 7}, \"crosshairColour\": 99}", f);
    std::fclose(f);
  }
  CHECK(loadSettings(path, r, err));
  CHECK(r.controls[Act::Jump][0] == InputBind::key(keys::letter('K')) && r.controls[Act::Jump][1].empty());
  CHECK(r.controls.isDefault(Act::Sprint) && r.controls.isDefault(Act::Pause) && r.controls.isDefault(Act::Work));
  CHECK(r.crosshairColour == kCrosshairColourCount - 1);
}

static void testWalker() {
  // A floor at y = 0, a wall from x = 3, and a low step (0.32 m) from z = 3 on.
  auto solid = [](DVec3 lo, DVec3 hi, double* top) {
    bool hit = false;
    double t = -1e9;
    auto box = [&](DVec3 a, DVec3 b) {
      if (lo.x < b.x && a.x < hi.x && lo.y < b.y && a.y < hi.y && lo.z < b.z && a.z < hi.z) {
        hit = true;
        t = std::max(t, b.y);
      }
    };
    box({-50, -1, -50}, {50, 0, 50});
    box({3, 0, -50}, {4, 5, 50});
    box({-50, 0, 3}, {2, 0.32, 40});
    if (hit && top) *top = t;
    return hit;
  };
  Walker w;
  w.pos = {0, 0.5, 0};
  WalkInput none;
  for (int i = 0; i < 60; ++i) w.step(none, 1 / 60.0f, solid);
  CHECK(w.grounded && std::abs(w.pos.y) < 0.01);  // fell onto the floor
  // Walk along +x (yaw pi/2) into the wall: stopped short of it.
  w.yaw = 1.5707963f;
  WalkInput fwd;
  fwd.forward = 1;
  for (int i = 0; i < 120; ++i) w.step(fwd, 1 / 60.0f, solid);
  CHECK(w.pos.x > 2.6 && w.pos.x < 3 - Walker::kHalfWidth + 1e-3);
  // Sprint is faster than walking; sneaking slower.
  auto distance = [&](WalkInput in) {
    Walker t;
    t.pos = {0, 0.0001, -20};
    t.grounded = true;
    for (int i = 0; i < 120; ++i) t.step(in, 1 / 60.0f, solid);
    return t.pos.z + 20;
  };
  WalkInput sprint = fwd, sneak = fwd;
  sprint.sprint = true;
  sneak.sneak = true;
  const double dWalk = distance(fwd), dSprint = distance(sprint), dSneak = distance(sneak);
  CHECK(dSprint > dWalk * 1.3 && dSneak < dWalk * 0.6 && dWalk > 6);
  // Walking into the low step climbs it.
  Walker s;
  s.pos = {0, 0.0001, 1};
  for (int i = 0; i < 120; ++i) s.step(fwd, 1 / 60.0f, solid);
  CHECK(s.pos.z > 3.2 && s.pos.y > 0.3);
  // A jump leaves the ground and comes back.
  Walker j;
  j.pos = {-5, 0.0001, -5};
  for (int i = 0; i < 5; ++i) j.step(none, 1 / 60.0f, solid);
  WalkInput jump;
  jump.jump = true;
  CHECK(j.step(jump, 1 / 60.0f, solid));
  double peak = 0;
  for (int i = 0; i < 90; ++i) {
    j.step(none, 1 / 60.0f, solid);
    peak = std::max(peak, j.pos.y);
  }
  CHECK(peak > 0.8 && peak < 1.3 && j.grounded);
  // Flying: no gravity; Jump rises, Sneak sinks, landing doesn't end it.
  j.setFlying(true);
  for (int i = 0; i < 60; ++i) j.step(none, 1 / 60.0f, solid);
  CHECK(j.flying && j.pos.y < 0.01 + 1e-3);
  for (int i = 0; i < 60; ++i) j.step(jump, 1 / 60.0f, solid);
  CHECK(j.pos.y > 4);
  const double high = j.pos.y;
  for (int i = 0; i < 60; ++i) j.step(none, 1 / 60.0f, solid);
  CHECK(std::abs(j.pos.y - high) < 0.6);  // hovers
  WalkInput down;
  down.sneak = true;
  for (int i = 0; i < 240; ++i) j.step(down, 1 / 60.0f, solid);
  CHECK(j.flying && j.pos.y < 0.01);
  // Swimming, in water below y = 0 over a bed 6 m down.
  auto bed = [](DVec3 lo, DVec3 hi, double* top) {
    if (lo.y < -6 && hi.y > -7) {
      if (top) *top = -6;
      return true;
    }
    return false;
  };
  auto wet = [](DVec3 p) { return p.y < 0; };
  // With the surface known, a swimmer floats with the head out...
  Walker f;
  f.pos = {0, -3, 0};
  f.waterSurface = 0.1;
  for (int i = 0; i < 300; ++i) f.step(none, 1 / 60.0f, bed, wet);
  CHECK(f.swimming && std::abs(f.pos.y - (0.1 - Walker::kFloatDepth)) < 0.05);
  CHECK(f.eye(false).y > 0.1 + 0.25);
  // ...rides up on a crest, still swimming though the chest is above sea level...
  f.waterSurface = 0.45;
  for (int i = 0; i < 120; ++i) f.step(none, 1 / 60.0f, bed, wet);
  CHECK(f.swimming && std::abs(f.pos.y - (0.45 - Walker::kFloatDepth)) < 0.08);
  // ...and dives with Sneak.
  for (int i = 0; i < 60; ++i) f.step(down, 1 / 60.0f, bed, wet);
  CHECK(f.swimming && f.pos.y < 0.45 - Walker::kFloatDepth - 0.8);
  // A current carries a swimmer along with it, but not someone walking on dry land.
  Walker c;
  c.pos = {0, -1.2, 0};
  c.waterSurface = 0;
  c.drift = {1.0, 0, 0};
  for (int i = 0; i < 120; ++i) c.step(none, 1 / 60.0f, bed, wet);
  CHECK(std::abs(c.pos.x - 2.0) < 0.15 && std::abs(c.pos.z) < 1e-6);
  Walker g;
  g.pos = {0, 0.0001, -20};
  g.drift = {1.0, 0, 0};
  for (int i = 0; i < 60; ++i) g.step(none, 1 / 60.0f, solid, wet);
  CHECK(std::abs(g.pos.x) < 1e-6);
  // Without a surface (the editor's water), the old slow sink.
  Walker o;
  o.pos = {0, -3, 0};
  for (int i = 0; i < 60; ++i) o.step(none, 1 / 60.0f, bed, wet);
  CHECK(o.swimming && o.pos.y < -3.2);
}

static void testUpdater() {
  CHECK(compareVersions("0.1.0", "0.1.0") == 0);
  CHECK(compareVersions("v0.1.0", "0.1") == 0);
  CHECK(compareVersions("0.2.0", "0.1.9") == 1);
  CHECK(compareVersions("0.10.0", "0.9.0") == 1);
  CHECK(compareVersions("1.0.0-beta", "1.0.0") == -1);
  CHECK(compareVersions("1.0.0", "1.0.0-rc1") == 1);
  CHECK(compareVersions("0.1.1", "0.1.0+build5") == 1);

  const std::string json = R"({"tag_name": "v0.2.0", "html_url": "https://example.invalid/r", "body": "Notes",
    "assets": [
      {"name": "PolyBrick-0.2.0-setup.exe", "browser_download_url": "https://example.invalid/setup.exe"},
      {"name": "PolyBrick-0.2.0-windows.zip", "browser_download_url": "https://example.invalid/w.zip"},
      {"name": "PolyBrick-0.2.0-windows.zip.sha256", "browser_download_url": "https://example.invalid/w.zip.sha256"}]})";
  ReleaseInfo r;
  std::string err;
  CHECK(parseRelease(json, r, err));
  CHECK(r.version == "0.2.0" && r.zipUrl == "https://example.invalid/w.zip" && r.zipName == "PolyBrick-0.2.0-windows.zip");
  CHECK(r.shaUrl == "https://example.invalid/w.zip.sha256" && r.notes == "Notes");
  CHECK(!parseRelease(R"({"tag_name": "v0.2.0", "assets": []})", r, err));
  CHECK(!parseRelease("{oops", r, err));
}

int main() {
  std::string errors;
  if (!g_lib.loadPack("data", errors)) {
    std::printf("can't load data: %s\n", errors.c_str());
    return 1;
  }
  testGroundAndStacking();
  testTurnAndLeadCycle();
  testBlockedAndGroups();
  testSettings();
  testControls();
  testWalker();
  testUpdater();
  return testResult();
}
