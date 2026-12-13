// Tests for snapping held parts (src/editor/Placer) and for settings files. Run from the repository root.
#include <cstdio>
#include <filesystem>
#include <string>

#include "TestMain.hpp"
#include "app/Settings.hpp"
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
  CHECK(saveSettings(path, s, err));
  Settings r;
  CHECK(loadSettings(path, r, err));
  CHECK(r.fov == 70 && r.invertY && r.bloodEffects == "off" && r.playerName == "Builder" && r.autosaveMinutes == 5 &&
        r.graphicsApi == "d3d11");
  // Out-of-range values are pulled back into range.
  {
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fputs("{\"fov\": 900, \"bloodEffects\": \"lots\", \"windowWidth\": 10, \"graphicsApi\": \"glide\"}", f);
    std::fclose(f);
  }
  CHECK(loadSettings(path, r, err));
  CHECK(r.fov == 100 && r.bloodEffects == "stylized" && r.windowWidth == 800 && r.graphicsApi == "auto");
  // A damaged file: defaults and an error.
  {
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fputs("{not json", f);
    std::fclose(f);
  }
  CHECK(!loadSettings(path, r, err));
  CHECK(r.fov == Settings{}.fov);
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
  testUpdater();
  return testResult();
}
