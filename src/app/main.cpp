// PolyBrick: the game's entry point. Finds the game files, loads settings, the part library and the survival rules,
// opens the window and runs the main menu, the creative editor or a survival world.
//
// Options (mostly for testing):
//   --creative          go straight to creative building     --menu   show the main menu (the default)
//   --survival NAME     go straight into the survival world NAME (made if it doesn't exist)
//   --worlds DIR        keep survival worlds here             --seed N, --difficulty relaxed|normal|demanding
//   --look YAW,PITCH    point the survival camera (degrees)   --time T  time of day, 0..1 (0.5 is noon)
//   --at X,Z            (survival) stand on the ground here, in metres
//   --day N             go to day N of the world (day 1 is the first of spring; with 12-day seasons, 13 is summer)
//   --inventory         open the survival inventory          --demo   (new world) a starter kit, a lit campfire, containers, an icebox, a drying
//                                                                    rack, and the field-to-table stations with a bread oven at work
//   --farm DAYS[,CROP]  (survival) level a field east of you, till a plot of every crop at four stages and water it
//                       for DAYS days (16 ripens them all; perennials need 18), then stand at its edge, on the wheat
//                       row or CROP's (a crop id: apple); needs warm weather
//   --station           open the last placed workstation's window   --open STATION   the last one of these (pb:icebox)
//   --walk, --work      hold W / the left mouse button the whole run (prints where you ended up and what you carry)
//   --sprint            --walk, sprinting
//   --root DIR          use this game folder (the one holding data/) instead of looking next to the exe
//   --load FILE         open this blueprint instead of the last autosave
//   --fresh             start with the welcome model: no autosave, no update check, settings not saved
//   --quality low|medium|high|ultra   graphics preset for this run
//   --bench N           time the last N frames and print where the time went
//   --animals ID[@M][!],.. put animals in front of you (survival; ! = tame)
//   --pose A            hold the animals still, side on, at point A of their attack (0..1 windup, 1..2 after);
//                       --pose rest: lying down; --pose fly: birds on the wing; --pose swim: birds afloat
//   --god               scripted runs: you can't be hurt
//   --slot N            hold hotbar slot N (survival, 1..9)    --hand ITEM  put that item from the pack in your hand
//   --wear ITEM         put on armour or a shield (repeat)     --block      hold the shield up
//   --diet P,S,G,F      set the four food groups (survival; protein, starch, greens, fat), --eat ID,N: eaten lately
//   --frames N          quit after N frames            --shot FILE   save a screenshot of the last frame (.png)
//   --size WxH          window size for this run       --hold PART   start holding a part (e.g. pb:brick_2x4)
//   --cursor X,Y        pretend the mouse is here      --click N     click (place) on frame N
//   --camera YAW,PITCH,DIST,X,Y,Z   point the camera   --check-update   check for updates even with --fresh
//   --gfx API           graphics API for this run: auto, vulkan, d3d12, d3d11 or opengl
//   --settings          (main menu) open the Settings window
//   --settings-page P   ... on this page (gameplay, controls, display, graphics, interface, system)
//   --controls-search T ... with this in the Controls page's search box
//   --stand X,Y,Z,YAW,PITCH[,FLY]   creative: stand (or fly, FLY=1) here, looking this way (degrees)
//   --update-self-test  check for an update and download it (without installing), print what happened, and quit
//   --boat MODE         (survival) a launched boat on open water nearby: deck, swim, helm (sails set), row, sail or turn
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <chrono>
#include <thread>

#include "app/Paths.hpp"
#include "app/ControlsInput.hpp"
#include "app/Settings.hpp"
#include "app/SettingsWindow.hpp"
#include "app/Updater.hpp"
#include "compat/raylib.hpp"
#include "core/util/Utf8Path.hpp"
#include "editor/Editor.hpp"
#include "game/MainMenu.hpp"
#include "game/SurvivalGame.hpp"
#include "life/Species.hpp"
#include "survival/Rules.hpp"
#include "world/WorldGen.hpp"
#include "render/BrickRenderer.hpp"
#include "imgui.h"
#include "ui/rlImGui.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#ifndef PB_VERSION
#define PB_VERSION "0.0.0-dev"
#endif

using namespace foundry::compat;

namespace {

FILE* g_log = nullptr;

void logLine(const std::string& s) {
  if (!g_log) return;
  std::fprintf(g_log, "%s\n", s.c_str());
  std::fflush(g_log);
}

void fatal(const std::string& msg) {
  logLine("error: " + msg);
#ifdef _WIN32
  MessageBoxA(nullptr, msg.c_str(), "PolyBrick", MB_OK | MB_ICONERROR);
#else
  std::fprintf(stderr, "%s\n", msg.c_str());
#endif
}

// For trying things out and for screenshots: tools, materials, food, parts, and a workbench and a lit campfire just
// in front of the player.
// Scripted runs (--animals pb:deer,pb:wolf@3!): puts animals in a row in front of you, 7 to 12 metres off (or as far as
// given after @); a ! at the end makes that one yours (tame).
void placeAnimals(pb::survival::SurvivalWorld& w, const pb::life::SpeciesLibrary& species, const std::string& list, float yaw,
                  bool sideOn = false, const std::string& still = "") {
  pb::life::Ecosystem* eco = w.life();
  if (!eco) return;
  w.safeRadius = 0;  // they're put right in front of you to be looked at: no safe area
  std::vector<pb::life::SpeciesIndex> ids;
  std::vector<double> dist;  // "pb:deer@2.5": that far ahead instead
  std::vector<bool> tame;    // "pb:wolf!": yours
  std::size_t at = 0;
  while (at <= list.size()) {
    const std::size_t comma = std::min(list.find(',', at), list.size());
    std::string item = list.substr(at, comma - at);
    const bool mine = !item.empty() && item.back() == '!';
    if (mine) item.pop_back();
    double d = -1;
    if (const std::size_t a = item.find('@'); a != std::string::npos) {
      d = std::atof(item.c_str() + a + 1);
      item.resize(a);
    }
    const pb::life::SpeciesIndex s = species.find(item);
    if (s != pb::life::kNoSpecies) {
      ids.push_back(s);
      dist.push_back(d);
      tame.push_back(mine);
    }
    at = comma + 1;
  }
  const pb::DVec3 p = w.player().pos;
  const double fx = std::sin(double(yaw)), fz = std::cos(double(yaw));
  for (std::size_t i = 0; i < ids.size(); ++i) {
    const double across = (double(i) - double(ids.size() - 1) / 2) * (sideOn ? 5.0 : 3.2);
    const double ahead = dist[i] > 0 ? dist[i] : 7 + 1.5 * double(i % 2) + 0.5 * double(ids.size());
    const double x = p.x + fx * ahead + fz * across, z = p.z + fz * ahead - fx * across;
    const double y = double(w.terrain().surfaceY(std::int64_t(std::floor(x / pb::world::kCellM)),
                                                 std::int64_t(std::floor(z / pb::world::kCellM)))) * pb::kPlateM;
    const std::uint32_t id = eco->spawn(ids[i], {x, y, z});
    if (tame[i]) eco->makeTame(id, w.time());
    if (pb::life::Creature* c = eco->findMut(id); c && sideOn) {  // facing left across the view, to see its shape
      c->yaw = yaw - 3.14159265f / 2;
      c->scale = 1;
      if (still == "rest") c->mode = pb::life::Mode::Rest;
      if (still == "fly") {  // held in the air, mid-stroke
        c->mode = pb::life::Mode::Fly;
        c->flying = true;
        c->pos.y += 2.0;
        c->flap = 1.2f;
      }
      if (still == "swim") {
        c->swimming = true;
        c->mode = pb::life::Mode::Idle;
      }
    }
  }
}

// Scripted runs (--boat deck|swim|helm|row|sail|turn): a wooden boat on open water near the start, launched, with
// oars, a mast and sail, an anchor and a workbench aboard. You stand on its deck (deck), swim beside it (swim), or are
// at its helm: still (helm), rowing (row), under sail (sail), or rowing hard to starboard (turn).
bool launchTestBoat(pb::SurvivalGame& g, const pb::PartLibrary& lib, const pb::survival::Rules& rules, const std::string& mode) {
  using namespace pb;
  survival::SurvivalWorld& w = g.world();
  const world::Terrain& t = w.terrain();
  auto deep = [&](std::int64_t x, std::int64_t z) { return t.column(x, z).height <= -10 && t.openWater(x, -1, z); };
  const std::int64_t sx = std::int64_t(std::floor(w.player().pos.x / world::kCellM)), sz = std::int64_t(std::floor(w.player().pos.z / world::kCellM));
  std::int64_t bx = 0, bz = 0;
  bool found = false;
  for (int r = 0; r < 600 && !found; ++r)
    for (std::int64_t i = -r; i <= r && !found; ++i)
      for (std::int64_t k = -r; k <= r && !found; ++k) {
        if (std::max(std::llabs(i), std::llabs(k)) != r) continue;
        const std::int64_t x = sx + i * 16, z = sz + k * 16;
        if (!deep(x, z)) continue;
        bool all = true;
        for (std::int64_t dx = -30; dx <= 30 && all; dx += 6)
          for (std::int64_t dz = -30; dz <= 30 && all; dz += 6) all = deep(x + dx, z + dz);
        if (all) bx = x, bz = z, found = true;
      }
  if (!found) {
    std::printf("boat: no open water near the start\n");
    return false;
  }
  const MaterialIndex wood = lib.findMaterial("pb:wood");
  auto put = [&](const char* id, IVec3 pos, Orientation rot = {}) {
    PartInstance p;
    p.id = w.scene().allocateId();
    p.def = lib.findPart(id);
    p.pos = pos;
    p.rot = rot;
    p.material = wood;
    PlacementOptions opt;
    opt.requireConnection = false;
    std::string why;
    if (!w.scene().addPart(p, opt, &why)) std::printf("boat: can't put %s: %s\n", id, why.c_str());
    return p.id;
  };
  const IVec3 B{bx * 10, 0, bz * 10};
  const int bw = 8, bl = 8, bricks = 3;
  const std::int64_t top = 4 + bricks * 12;
  put("pb:plate_8x8", B);
  for (int b = 0; b < bricks; ++b)
    for (int x = 0; x < bw; ++x)
      for (int z = 0; z < bl; ++z)
        if (x == 0 || z == 0 || x == bw - 1 || z == bl - 1) put("pb:brick_1x1", {B.x + x * 10, 4 + b * 12, B.z + z * 10});
  const PartId rudder = put("pb:rudder", {B.x + 50, top - 30, B.z - 20});
  put("pb:oar", {B.x + 50, top - 27, B.z + 40});
  put("pb:oar", {B.x + 30, top - 27, B.z + 50}, Orientation::yaw(2));
  put("pb:anchor", {B.x + 70, top - 20, B.z + 20});
  put("pb:mast", {B.x + 50, 4, B.z + 60});
  put("pb:sail", {B.x + 50 + 5 - 32, 4 + 116 - 74, B.z + 60});
  w.scene().takeEvents();
  std::uint32_t vid = 0;
  w.player().pos = {(B.x + 55) * kTickM, 4 * kTickM, (B.z + 25) * kTickM};
  const survival::Result r = w.launch(rudder, &vid);
  std::printf("boat: %s\n", r.message.c_str());
  if (!r.ok) return false;
  // A workbench on the floor, forward.
  const survival::ItemIndex bench = rules.findItem("pb:workbench");
  w.player().inv.add(bench, 1);
  for (int k = 0; k < survival::Inventory::kSlots; ++k)
    if (w.player().inv.slots[std::size_t(k)].item == bench) {
      const survival::Vessel* v = w.vessel(vid);
      const IVec3 o{std::int64_t(std::lround(v->pos.x / kTickM)), std::int64_t(std::lround(v->pos.y / kTickM)), std::int64_t(std::lround(v->pos.z / kTickM))};
      const survival::Result s = w.placeStationOn(vid, k, {(B.x + 10 - o.x) / 10, (4 - o.y) / 4, (B.z + 20 - o.z) / 10}, 1);
      if (!s.ok) std::printf("boat: workbench: %s\n", s.message.c_str());
      break;
    }
  if (mode == "swim") {
    // In the sea beside it, a few metres off its starboard side, looking back at it.
    const survival::Vessel* v = w.vessel(vid);
    const DVec3 m = v->middle();
    w.player().pos = {m.x + 6.0, -0.6, m.z - 2.0};
    return true;
  }
  if (mode != "deck") {
    const survival::Result h = w.takeHelm(vid);
    if (!h.ok) std::printf("boat: helm: %s\n", h.message.c_str());
    g.setScriptHelm(mode == "row" || mode == "turn" ? 1.0f : 0.0f, mode == "turn" ? 1.0f : 0.0f, mode == "sail" || mode == "helm");
  }
  return true;
}

// --farm DAYS: a field for pictures, east of where the player stands: a plot of every crop at every stage, the
// ground levelled, tilled, sown in turn and watered every day for DAYS days (16 ripens them all). Needs a warm day.
void demoFarm(pb::survival::SurvivalWorld& w, const pb::survival::Rules& rules, int days, const std::string& row) {
  using namespace pb::survival;
  Player& pl = w.player();
  pb::world::Terrain& t = w.terrain();
  const auto even = [](std::int64_t v) { return v - (v % 2 + 2) % 2; };
  const std::int64_t px = std::int64_t(std::floor(pl.pos.x / pb::world::kCellM)), pz = std::int64_t(std::floor(pl.pos.z / pb::world::kCellM));
  const int crops = int(rules.crops().size());
  const std::int64_t x0 = even(px + 22), x1 = x0 + 16, z0 = even(pz - 2 * crops), z1 = z0 + 4 * crops;
  // Level the field just below the lowest ground in it: every cell that was a top cell becomes air, so what grew there
  // goes.
  std::int64_t lo = INT64_MAX, hi = INT64_MIN;
  for (std::int64_t x = x0 - 3; x <= x1 + 1; ++x)
    for (std::int64_t z = z0 - 1; z <= z1 + 1; ++z) {
      lo = std::min(lo, std::int64_t(t.surfaceY(x, z)));
      hi = std::max(hi, std::int64_t(t.surfaceY(x, z)));
    }
  const std::int64_t top = lo - 2;
  for (std::int64_t x = x0 - 3; x <= x1 + 1; ++x)
    for (std::int64_t z = z0 - 1; z <= z1 + 1; ++z) {
      for (std::int64_t y = top + 1; y <= hi + 1; ++y) t.setCell(x, y, z, pb::world::Mat::Air);
      t.setCell(x, top, z, pb::world::Mat::Grass);
    }
  const auto home = pl.pos;
  auto give = [&](const char* id, int n) {
    const ItemIndex i = rules.findItem(id);
    if (i != kNoItem) pl.inv.add(i, n);
  };
  auto slotOf = [&](ItemIndex it) {
    for (int i = 0; i < Inventory::kSlots; ++i)
      if (pl.inv.slots[std::size_t(i)].item == it && !pl.inv.slots[std::size_t(i)].empty()) return i;
    return -1;
  };
  // Work from an empty pack, so every seed and pot has room; the player's own comes back after.
  const Inventory keep = pl.inv;
  pl.inv = Inventory{&rules};
  give("pb:iron_hoe", 1);
  if (pl.inv.bestTool("hoe") < 0) give("pb:copper_hoe", 1);
  const ItemIndex pot = rules.findItem("pb:pot_of_water"), emptyPot = rules.findItem("pb:fired_pot");
  struct Sown {
    pb::world::CellPos cell;
    CropIndex crop;
    int start;
  };
  std::vector<Sown> sown;
  for (int c = 0; c < crops; ++c) {
    const CropDef& cd = rules.crop(CropIndex(c));
    for (int k = 0; k < 4; ++k) {
      const int start = k == 0 ? days - 1 : k == 1 ? days - int(std::lround(cd.days * 0.45)) : k == 2 ? days - int(std::lround(cd.days * 0.8)) : 0;
      sown.push_back({{x0 + 1 + 4 * k, top, z0 + 1 + 4 * c}, CropIndex(c), std::max(0, start)});
    }
  }
  int failed = 0;
  std::map<std::string, int> why;  // what went wrong, how often
  for (int d = 0; d <= days; ++d) {
    for (const Sown& s : sown) {
      pl.pos = {(s.cell.x - 2.5) * pb::world::kCellM, (top + 1) * pb::kPlateM, (s.cell.z + 0.5) * pb::world::kCellM};
      pl.needs = Needs{};
      if (!w.plotAt(s.cell)) {
        if (pl.inv.bestTool("hoe") < 0) give("pb:iron_hoe", 1);
        const Result r = w.till(s.cell);
        if (!r.ok) {
          ++failed;
          ++why["till: " + r.message];
          continue;
        }
      }
      if (d == s.start) {
        pl.inv.add(rules.crop(s.crop).seed, 1);
        const Result r = w.sow(s.cell, slotOf(rules.crop(s.crop).seed));
        if (!r.ok) {
          ++failed;
          ++why["sow " + rules.crop(s.crop).id + ": " + r.message + (w.player().dead ? " (dead)" : "")];
        }
      }
      if (pot != kNoItem) {
        pl.inv.add(pot, 1);
        w.water(s.cell, slotOf(pot));
        pl.inv.remove(pot, pl.inv.count(pot));
        if (emptyPot != kNoItem) pl.inv.remove(emptyPot, pl.inv.count(emptyPot));
      }
    }
    if (d < days) {
      w.setTime(w.time() + w.daySeconds());
      w.tick(0.5f, {});
    }
  }
  // Stand at the west edge of the field, on the wheat row (or the crop named after the days: --farm 20,apple), looking
  // along it (yaw 90 looks east).
  int standRow = 0;
  for (int c = 0; c < crops; ++c)
    if (rules.crop(CropIndex(c)).id == row) standRow = c;
  pl.pos = {(x0 - 1.5) * pb::world::kCellM, (top + 1) * pb::kPlateM, (z0 + 1 + 4 * standRow) * pb::world::kCellM};
  pl.spawn = home;
  pl.needs = Needs{};
  pl.inv = keep;
  int unlevel = 0;
  for (std::int64_t x = x0 - 3; x <= x1 + 1; ++x)
    for (std::int64_t z = z0 - 1; z <= z1 + 1; ++z)
      if (t.surfaceY(x, z) != top + 1) ++unlevel;
  std::fprintf(stderr, "farm: %zu plots, %d days, %d steps failed; field x %lld..%lld, z %lld..%lld at y %lld, %d cells not level\n",
               sown.size(), days, failed, (long long)x0, (long long)x1, (long long)z0, (long long)z1, (long long)top, unlevel);
  for (const auto& [what, n] : why) std::fprintf(stderr, "  %d x %s\n", n, what.c_str());
}

void giveDemoKit(pb::survival::SurvivalWorld& w, const pb::survival::Rules& rules, const pb::PartLibrary& lib) {
  pb::survival::Inventory& inv = w.player().inv;
  auto give = [&](const char* id, int n) {
    const pb::survival::ItemIndex i = rules.findItem(id);
    if (i < rules.items().size()) inv.add(i, n);
  };
  give("pb:stone_axe", 1);
  give("pb:stone_pick", 1);
  give("pb:flint_knife", 1);
  give("pb:flint_spear", 1);
  give("pb:short_bow", 1);
  give("pb:bronze_sword", 1);
  give("pb:stone_mace", 1);
  give("pb:sling", 1);
  give("pb:berries", 8);  // the hotbar ends here
  give("pb:flint_arrow", 20);
  give("pb:flint_javelin", 5);
  give("pb:atlatl", 1);
  give("pb:flint_dart", 12);
  give("pb:slingshot", 1);
  give("pb:bronze_shield", 1);
  give("pb:leather_armor", 1);
  give("pb:bronze_helmet", 1);
  give("pb:cooked_meat", 3);
  give("pb:nuts", 6);
  give("pb:flatbread", 2);
  give("pb:wild_greens", 6);
  give("pb:log", 20);
  give("pb:stone", 20);
  give("pb:stick", 20);
  give("pb:plank", 12);
  give("pb:campfire", 1);
  give("pb:workbench", 1);
  give("pb:copper_shovel", 1);
  give("pb:copper_hoe", 1);
  give("pb:wheat", 8);
  give("pb:carrot_seeds", 6);
  give("pb:beans", 6);
  give("pb:pot_of_water", 3);
  const pb::MaterialIndex wood = lib.findMaterial("pb:wood");
  for (const char* part : {"pb:brick_2x4", "pb:brick_2x2", "pb:plate_2x4", "pb:brick_1x4"})
    if (lib.findPart(part) != pb::kNoPart) inv.addPart(lib.findPart(part), wood, 12);
  const pb::DVec3 p = w.player().pos;
  const double yaw = w.player().yaw;
  auto placeAt = [&](const char* item, double ahead, double side) -> std::uint32_t {
    int slot = -1;
    for (int i = 0; i < pb::survival::Inventory::kSlots; ++i)
      if (!inv.slots[std::size_t(i)].empty() && rules.item(inv.slots[std::size_t(i)].item).id == item) slot = i;
    if (slot < 0) return 0;
    const double x = p.x + std::sin(yaw) * ahead + std::cos(yaw) * side, z = p.z + std::cos(yaw) * ahead - std::sin(yaw) * side;
    const std::int64_t cx = std::int64_t(std::floor(x / pb::kStudM)), cz = std::int64_t(std::floor(z / pb::kStudM));
    // Step over there for a moment, so a spot out of reach from here can be used too.
    const double d = std::max(1e-6, std::hypot(x - p.x, z - p.z)), back = std::min(d, 1.5) / d;
    w.player().pos = {x - (x - p.x) * back, p.y, z - (z - p.z) * back};
    std::uint32_t placed = 0;
    // The spot asked for, or the nearest clear, flat one around it.
    for (int r = 0; r <= 4 && !placed; ++r)
      for (int ox = -r; ox <= r && !placed; ++ox)
        for (int oz = -r; oz <= r && !placed; ++oz) {
          if (std::max(std::abs(ox), std::abs(oz)) != r) continue;
          for (int dy = 0; dy < 6 && !placed; ++dy) {
            const pb::world::CellPos c{cx - 2 + ox, w.terrain().surfaceY(cx + ox, cz + oz) + dy, cz - 2 + oz};
            if (w.placeStation(slot, c, 0).ok) placed = w.stations().back().id;
          }
        }
    w.player().pos = p;
    return placed;
  };
  placeAt("pb:workbench", 4.0, -1.6);
  if (const std::uint32_t fire = placeAt("pb:campfire", 3.0, 1.4)) {
    for (int i = 0; i < pb::survival::Inventory::kSlots; ++i)
      if (!inv.slots[std::size_t(i)].empty() && rules.item(inv.slots[std::size_t(i)].item).id == "pb:log") {
        w.addFuel(fire, i, 4);
        break;
      }
    w.setLit(fire, true);
  }
  // Somewhere to keep food: a crate, a chest with food going off, a drying rack at work, a salt pan, and an icebox
  // (last, so --station opens it) with ice in it.
  struct Food { const char* id; int n; float fresh; };
  auto fill = [&](std::uint32_t box, std::initializer_list<Food> foods) {
    for (const Food& f : foods) {
      const pb::survival::ItemIndex i = rules.findItem(f.id);
      if (i >= rules.items().size()) continue;
      // Through an empty slot, so it doesn't mix with what's in the pack.
      for (int k = pb::survival::Inventory::kSlots - 1; k >= 0; --k)
        if (inv.slots[std::size_t(k)].empty()) {
          inv.slots[std::size_t(k)] = {i, f.n, 0, f.fresh};
          w.store(box, k);
          break;
        }
    }
  };
  give("pb:crate", 1);
  give("pb:chest", 1);
  give("pb:drying_rack", 1);
  give("pb:salt_pan", 1);
  give("pb:icebox", 1);
  placeAt("pb:crate", 4.4, 2.4);
  if (const std::uint32_t chest = placeAt("pb:chest", 0.4, 4.4))
    fill(chest, {Food{"pb:berries", 12, 0.9f}, Food{"pb:raw_meat", 4, 0.7f}, Food{"pb:cooked_meat", 3, 0.35f},
                 Food{"pb:nuts", 20, 0.97f}, Food{"pb:wild_greens", 6, 0.6f}, Food{"pb:rot", 3, 1}, Food{"pb:stone", 15, 1}});
  // Queue work at a station out of reach: step over to it for a moment.
  auto queueAt = [&](std::uint32_t id, const char* process, int batches) {
    const pb::DVec3 c = w.stationCenter(*w.station(id));
    w.player().pos = {c.x - 1.0, p.y, c.z};
    w.queue(id, rules.findProcess(process), batches);
    w.player().pos = p;
  };
  if (const std::uint32_t rack = placeAt("pb:drying_rack", 7.5, -0.6)) {
    give("pb:raw_meat", 4);
    queueAt(rack, "dry_meat", 2);
  }
  std::uint32_t pan = 0;
  for (const auto& [ahead, side] : {std::pair{7.0, 2.6}, std::pair{6.5, -3.4}, std::pair{-0.6, -3.8}})
    if (!pan) pan = placeAt("pb:salt_pan", ahead, side);
  if (pan) {
    give("pb:pot_of_water", 1);
    queueAt(pan, "evaporate_salt", 1);
  }
  if (const std::uint32_t box = placeAt("pb:icebox", 1.8, 3.4))
    fill(box, {Food{"pb:raw_meat", 4, 0.95f}, Food{"pb:berries", 10, 0.9f}, Food{"pb:ice", 8, 0.85f},
               Food{"pb:salted_meat", 3, 1}, Food{"pb:cooked_meat", 2, 0.8f}, Food{"pb:ice", 4, 0.6f}});
  // From field to table (0.19.1): a bread oven at work, a threshing floor, a quern, a crock and a compost heap in a
  // row further on, and in the pack a sickle, a flail, sheaves, compost and a loaf to try them with.
  for (const char* id : {"pb:bread_oven", "pb:threshing_floor", "pb:quern", "pb:crock", "pb:compost_heap"}) give(id, 1);
  if (const std::uint32_t oven = placeAt("pb:bread_oven", 10.5, -2.2)) {
    give("pb:log", 2);
    for (int i = 0; i < pb::survival::Inventory::kSlots; ++i)
      if (!inv.slots[std::size_t(i)].empty() && rules.item(inv.slots[std::size_t(i)].item).id == "pb:log") {
        w.addFuel(oven, i, 2);
        break;
      }
    w.setLit(oven, true);
    give("pb:wheat_flour", 3);
    give("pb:pot_of_water", 1);
    queueAt(oven, "bake_bread", 1);
  }
  placeAt("pb:threshing_floor", 10.6, 0.6);
  placeAt("pb:quern", 10.2, 2.8);
  placeAt("pb:crock", 10.2, 4.0);
  if (const std::uint32_t barrel = placeAt("pb:barrel", 10.4, 5.6)) {
    give("pb:wine", 4);
    queueAt(barrel, "age_wine", 1);
  }
  placeAt("pb:compost_heap", 10.6, -4.6);
  give("pb:flint_sickle", 1);
  give("pb:flail", 1);
  give("pb:wheat_sheaf", 6);
  give("pb:compost", 3);
  give("pb:bread", 2);
  give("pb:cider", 2);
  give("pb:apple_sapling", 2);
  give("pb:strawberry_runner", 4);
  give("pb:ice", 3);
  give("pb:salt", 4);
  give("pb:jerky", 6);
  give("pb:pemmican", 2);
  // Food in the pack at different stages, to show the freshness bars.
  for (pb::survival::ItemStack& st : inv.slots) {
    if (st.empty()) continue;
    const std::string& id = rules.item(st.item).id;
    if (id == "pb:berries") st.fresh = 0.42f;
    if (id == "pb:cooked_meat") st.fresh = 0.15f;
    if (id == "pb:wild_greens") st.fresh = 0.8f;
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::string rootArg, load, shot, hold, survivalName, worldsArg, difficulty, gfx, animals, quality;
  int frames = -1, clickFrame = -1, width = 0, height = 0, bench = 0;
  bool fresh = false, forceCheck = false, hasCursor = false, hasCam = false, creative = false, hasLook = false,
       openInv = false, demo = false, openStation = false, walk = false, work = false, openSettings = false,
       sprint = false;
  float cx = 0, cy = 0, cam[6] = {0, 0, 0, 0, 0, 0}, look[2] = {0, 0}, timeOfDay = -1, dayArg = -1, stand[6] = {0, 0, 0, 0, 0, 0};
  int farmDays = -1;
  std::string farmRow = "wheat";
  float diet[4] = {0, 0, 0, 0};
  bool hasDiet = false;
  std::string handItem, openDef;
  std::vector<std::string> wearItems;
  bool scriptBlock = false, god = false;
  float pose = -1;
  std::string poseStill;  // rest, fly or swim
  int slot = -1;
  std::vector<std::pair<std::string, int>> eaten;
  int hasStand = 0;
  bool hasAt = false;
  double atXZ[2] = {0, 0};  // metres: doubles, so a spot thousands of km out is exact
  std::string settingsPage, controlsSearch;
  std::string boatMode;
  unsigned long long seed = 0;
  for (int i = 1; i < argc; ++i) {
    auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
    if (!std::strcmp(argv[i], "--root")) rootArg = next();
    else if (!std::strcmp(argv[i], "--load")) load = next();
    else if (!std::strcmp(argv[i], "--fresh")) fresh = true;
    else if (!std::strcmp(argv[i], "--frames")) frames = std::atoi(next());
    else if (!std::strcmp(argv[i], "--shot")) shot = next();
    else if (!std::strcmp(argv[i], "--hold")) hold = next();
    else if (!std::strcmp(argv[i], "--click")) clickFrame = std::atoi(next());
    else if (!std::strcmp(argv[i], "--check-update")) forceCheck = true;
    else if (!std::strcmp(argv[i], "--size")) std::sscanf(next(), "%dx%d", &width, &height);
    else if (!std::strcmp(argv[i], "--cursor")) hasCursor = std::sscanf(next(), "%f,%f", &cx, &cy) == 2;
    else if (!std::strcmp(argv[i], "--creative")) creative = true;
    else if (!std::strcmp(argv[i], "--menu")) creative = false;
    else if (!std::strcmp(argv[i], "--survival")) survivalName = next();
    else if (!std::strcmp(argv[i], "--worlds")) worldsArg = next();
    else if (!std::strcmp(argv[i], "--seed")) seed = std::strtoull(next(), nullptr, 10);
    else if (!std::strcmp(argv[i], "--difficulty")) difficulty = next();
    else if (!std::strcmp(argv[i], "--time")) timeOfDay = float(std::atof(next()));
    else if (!std::strcmp(argv[i], "--day")) dayArg = float(std::atof(next()));
    else if (!std::strcmp(argv[i], "--at")) hasAt = std::sscanf(next(), "%lf,%lf", &atXZ[0], &atXZ[1]) == 2;
    else if (!std::strcmp(argv[i], "--inventory")) openInv = true;
    else if (!std::strcmp(argv[i], "--demo")) demo = true;
    else if (!std::strcmp(argv[i], "--farm")) {
      const std::string v = next();
      farmDays = std::atoi(v.c_str());
      if (const auto comma = v.find(','); comma != std::string::npos) farmRow = v.substr(comma + 1);
    }
    else if (!std::strcmp(argv[i], "--boat")) boatMode = next();
    else if (!std::strcmp(argv[i], "--animals")) animals = next();
    else if (!std::strcmp(argv[i], "--slot")) slot = std::atoi(next()) - 1;
    else if (!std::strcmp(argv[i], "--hand")) handItem = next();
    else if (!std::strcmp(argv[i], "--wear")) wearItems.push_back(next());
    else if (!std::strcmp(argv[i], "--block")) scriptBlock = true;
    else if (!std::strcmp(argv[i], "--god")) god = true;
    else if (!std::strcmp(argv[i], "--pose")) {
      const char* a = next();
      if (!std::strcmp(a, "rest") || !std::strcmp(a, "fly") || !std::strcmp(a, "swim")) poseStill = a;
      pose = !poseStill.empty() ? 9.0f : float(std::atof(a));  // past the follow-through: no attack showing
    }
    else if (!std::strcmp(argv[i], "--diet")) hasDiet = std::sscanf(next(), "%f,%f,%f,%f", &diet[0], &diet[1], &diet[2], &diet[3]) == 4;
    else if (!std::strcmp(argv[i], "--eat")) {
      const std::string a = next();
      const std::size_t c = a.find(',');
      eaten.push_back({a.substr(0, c), c == std::string::npos ? 1 : std::atoi(a.c_str() + c + 1)});
    }
    else if (!std::strcmp(argv[i], "--bench")) bench = std::atoi(next());
    else if (!std::strcmp(argv[i], "--quality")) quality = next();
    else if (!std::strcmp(argv[i], "--gfx")) gfx = next();
    else if (!std::strcmp(argv[i], "--settings")) openSettings = true;
    else if (!std::strcmp(argv[i], "--settings-page")) {
      openSettings = true;
      settingsPage = next();
    } else if (!std::strcmp(argv[i], "--controls-search")) controlsSearch = next();
    else if (!std::strcmp(argv[i], "--stand"))
      hasStand = std::sscanf(next(), "%f,%f,%f,%f,%f,%f", &stand[0], &stand[1], &stand[2], &stand[3], &stand[4], &stand[5]);
    else if (!std::strcmp(argv[i], "--walk")) walk = true;
    else if (!std::strcmp(argv[i], "--sprint")) walk = sprint = true;
    else if (!std::strcmp(argv[i], "--work")) work = true;
    else if (!std::strcmp(argv[i], "--station")) openStation = true;
    else if (!std::strcmp(argv[i], "--open")) openStation = true, openDef = next();
    else if (!std::strcmp(argv[i], "--look")) hasLook = std::sscanf(next(), "%f,%f", &look[0], &look[1]) == 2;
    else if (!std::strcmp(argv[i], "--camera"))
      hasCam = std::sscanf(next(), "%f,%f,%f,%f,%f,%f", &cam[0], &cam[1], &cam[2], &cam[3], &cam[4], &cam[5]) == 6;
  }

  for (int i = 1; i < argc; ++i)
    if (!std::strcmp(argv[i], "--update-self-test")) {
      pb::Updater u(PB_VERSION, pb::paths::userDir());
      auto wait = [&] {
        while (u.state() == pb::Updater::State::Checking || u.state() == pb::Updater::State::Downloading)
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
      };
      u.checkAsync();
      wait();
      std::printf("check: %s\n", u.message().c_str());
      if (u.state() == pb::Updater::State::Available) {
        u.downloadAsync();
        wait();
        std::printf("download: %s\n", u.message().c_str());
      }
      const auto st = u.state();
      return (st == pb::Updater::State::UpToDate || st == pb::Updater::State::Ready) ? 0 : 1;
    }

  pb::EditorPaths paths;
  paths.gameRoot = pb::paths::findGameRoot(rootArg);
  paths.userDir = pb::paths::userDir();
  paths.blueprintDir = pb::paths::blueprintDir();
  paths.settingsFile = pb::u8string(pb::u8path(paths.userDir) / "settings.json");
  pb::paths::ensureDir(paths.userDir);
  if (!fresh) g_log = std::fopen(pb::u8string(pb::u8path(paths.userDir) / "polybrick.log").c_str(), "w");
  {
    const std::time_t now = std::time(nullptr);
    char when[64];
    std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    logLine(std::string("PolyBrick ") + PB_VERSION + ", started " + when);
  }
  if (paths.gameRoot.empty()) {
    fatal("PolyBrick can't find its game files (the data folder). Please reinstall the game.");
    return 1;
  }
  logLine("game folder: " + paths.gameRoot);

  pb::Settings settings;
  std::string err;
  if (!fresh && !pb::loadSettings(paths.settingsFile, settings, err))
    logLine("settings file damaged, using defaults: " + err);
  if (!quality.empty() && !pb::applyQuality(settings, quality.c_str())) logLine("no such quality preset: " + quality);
  if (width > 0 && height > 0) {
    settings.windowWidth = width;
    settings.windowHeight = height;
    settings.fullscreen = false;
  }

  pb::PartLibrary lib;
  err.clear();
  if (!lib.loadPack(pb::u8string(pb::u8path(paths.gameRoot) / "data"), err)) {
    fatal("The game's part data is damaged. Please reinstall the game.\n\n" + err.substr(0, 1500));
    return 1;
  }
  logLine("parts: " + std::to_string(lib.partCount()));

  unsigned flags = FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT;
  if (settings.vsync) flags |= FLAG_VSYNC_HINT;
  SetConfigFlags(flags);
  const std::string api = gfx.empty() ? settings.graphicsApi : gfx;
  if (!SetGraphicsApi(api.c_str())) logLine("unknown graphics API '" + api + "', using automatic");
  InitWindow(settings.windowWidth, settings.windowHeight, "PolyBrick");
  if (!IsWindowReady()) {
    fatal("PolyBrick couldn't start its graphics. It needs a graphics card that supports Vulkan 1.3, Direct3D 12, "
          "Direct3D 11 or OpenGL 3.3, with up-to-date drivers.");
    return 1;
  }
  logLine(std::string("graphics: ") + GetGraphicsApiName() + " on " + GetGraphicsDeviceName() +
          (api == "auto" || api == GetGraphicsApiId() ? "" : " (" + api + " couldn't start)"));
  SetExitKey(0);
  SetWindowMinSize(800, 600);
  SetTargetFPS(settings.fpsLimit);
  if (settings.fullscreen) ToggleFullscreen();
  rlImGuiSetup(true);

  pb::BrickRenderer renderer;
  err.clear();
  if (!renderer.init(lib, paths.gameRoot, err)) {
    fatal("PolyBrick couldn't start its renderer.\n\n" + err);
    CloseWindow();
    return 1;
  }
  if (!err.empty()) logLine("missing meshes (drawn as boxes):\n" + err);

  pb::Updater updater(PB_VERSION, paths.userDir);
  if ((settings.checkForUpdates && !fresh) || forceCheck) updater.checkAsync();

  // Survival rules and nature. Creative still works if these are damaged.
  pb::survival::Rules rules;
  pb::world::FeatureLibrary features;
  std::string survivalError;
  {
    std::string e;
    if (!features.load(pb::u8string(pb::u8path(paths.gameRoot) / "data" / "world" / "features.json"), e) ||
        !rules.load(pb::u8string(pb::u8path(paths.gameRoot) / "data" / "survival"), lib, e)) {
      survivalError = "the survival data is damaged. Please reinstall the game.";
      logLine("survival data: " + e);
    }
  }
  // Wildlife. Without it, survival worlds are empty of animals but still play.
  pb::life::SpeciesLibrary species;
  bool haveSpecies = false;
  {
    std::string e;
    haveSpecies = species.load(pb::u8string(pb::u8path(paths.gameRoot) / "data" / "life" / "species.json"), e);
    if (!haveSpecies) logLine("wildlife data (no animals this time): " + e);
  }
  const std::string worldsDir = !worldsArg.empty() ? worldsArg
                                : fresh            ? pb::u8string(pb::u8path(paths.userDir) / "test-worlds")
                                                   : pb::paths::worldsDir();
  pb::paths::ensureDir(worldsDir);

  enum class Mode { Menu, Creative, Survival } mode = Mode::Menu;
  std::unique_ptr<pb::Editor> editor;
  std::unique_ptr<pb::SurvivalGame> game;
  pb::MainMenu menu(settings, updater, worldsDir, paths.settingsFile, survivalError.empty(), survivalError);
  if (openSettings) menu.openSettings();
  {
    const char* pages[] = {"gameplay", "controls", "display", "graphics", "interface", "system"};
    for (int i = 0; i < 6; ++i)
      if (settingsPage == pages[i]) pb::showSettingsPage(pb::SettingsPage(i));
    if (!controlsSearch.empty()) pb::setControlsSearch(controlsSearch.c_str());
  }
  const bool scripted = frames > 0;

  auto saveSettingsNow = [&] {
    if (fresh) return;
    std::string e;
    if (!pb::saveSettings(paths.settingsFile, settings, e)) logLine("can't save settings: " + e);
  };
  auto startCreative = [&] {
    editor = std::make_unique<pb::Editor>(lib, renderer, settings, updater, paths);
    const std::string autosavePath = pb::u8string(pb::u8path(paths.blueprintDir) / "autosave.pbb");
    std::error_code ec;
    if (!load.empty()) editor->loadBlueprint(load, false);
    else if (!fresh && std::filesystem::exists(pb::u8path(autosavePath), ec) && editor->loadBlueprint(autosavePath, false)) {
    } else editor->buildWelcomeModel();
    if (scripted) editor->setNoInput(true);
    if (hasCam) editor->setCamera(cam[0], cam[1], cam[2], {cam[3], cam[4], cam[5]});
    if (hasStand >= 5)
      editor->setWalker({stand[0], stand[1], stand[2]}, stand[3] * 3.14159265f / 180, stand[4] * 3.14159265f / 180, hasStand >= 6 && stand[5] != 0);
    if (hasCursor) editor->setCursorOverride({cx, cy});
    if (!hold.empty()) editor->holdNewPart(lib.findPart(hold));
    mode = Mode::Creative;
    logLine("creative");
  };
  // Opens a world folder; `info` set means make a new world there.
  auto startSurvival = [&](const std::string& dir, const pb::survival::WorldInfo* info) -> bool {
    std::string e;
    std::unique_ptr<pb::survival::SurvivalWorld> w;
    if (info) {
      pb::survival::WorldInfo in = *info;
      in.game = PB_VERSION;
      w = std::make_unique<pb::survival::SurvivalWorld>(rules, features, in, haveSpecies ? &species : nullptr);
      w->startNew();
      if (demo) giveDemoKit(*w, rules, lib);
      if (!pb::paths::ensureDir(dir) || !w->save(dir, e)) {
        menu.setError("Couldn't make the world folder: " + e);
        return false;
      }
    } else {
      pb::survival::WorldInfo in;
      double t = 0;
      if (!pb::survival::SurvivalWorld::readInfo(dir, in, &t, e)) {
        menu.setError("That world can't be opened: " + e);
        return false;
      }
      w = std::make_unique<pb::survival::SurvivalWorld>(rules, features, in, haveSpecies ? &species : nullptr);
      if (!w->load(dir, e)) {
        menu.setError("That world can't be opened: " + e);
        return false;
      }
    }
    pb::SurvivalPaths sp{paths.gameRoot, dir, paths.settingsFile};
    game = std::make_unique<pb::SurvivalGame>(rules, features, renderer, settings, updater, sp, std::move(w));
    if (scripted) game->setNoInput(true);
    if (hasLook) game->setLook(look[0] * 3.14159265f / 180, look[1] * 3.14159265f / 180);
    if (!animals.empty() && haveSpecies)
      placeAnimals(game->world(), species, animals, hasLook ? look[0] * 3.14159265f / 180 : 0, pose >= 0, poseStill);
    if (pose >= 0) {
      game->world().freezeLife = true;
      game->setPoseOverride(pose);
    }
    if (hasAt) {
      // Scripted runs: stand on the ground at this spot (metres).
      pb::survival::Player& pl = game->world().player();
      const std::int64_t gx = std::int64_t(std::floor(atXZ[0] / pb::world::kCellM)), gz = std::int64_t(std::floor(atXZ[1] / pb::world::kCellM));
      pl.pos = {atXZ[0], std::max(0, int(game->world().terrain().surfaceY(gx, gz))) * pb::kPlateM, atXZ[1]};
    }
    if (dayArg >= 1) game->world().setTime((std::floor(dayArg) - 1 + game->world().timeOfDay()) * game->world().daySeconds());
    if (farmDays >= 0) demoFarm(game->world(), rules, farmDays, farmRow);
    if (timeOfDay >= 0) game->setTimeOfDay(timeOfDay);
    if (slot >= 0 && slot < 9) game->world().player().hotbar = slot;
    for (const std::string& id : wearItems) {
      // Give it, and put it on.
      const pb::survival::ItemIndex it = rules.findItem(id);
      pb::survival::Inventory& inv = game->world().player().inv;
      if (it == pb::survival::kNoItem || inv.add(it, 1) > 0) continue;
      for (int k = pb::survival::Inventory::kSlots - 1; k >= 0; --k)
        if (inv.slots[std::size_t(k)].item == it) {
          game->world().putOn(k);
          break;
        }
    }
    if (scriptBlock) game->setScriptBlock(true);
    if (god) game->setScriptGod(true);
    if (!handItem.empty()) {
      // Swap that item from the pack into the hand.
      pb::survival::Player& pl = game->world().player();
      for (auto& st : pl.inv.slots)
        if (!st.empty() && rules.item(st.item).id == handItem) {
          std::swap(st, pl.inv.slots[std::size_t(pl.hotbar)]);
          break;
        }
    }
    if (!boatMode.empty()) launchTestBoat(*game, lib, rules, boatMode);
    if (hasDiet) game->world().player().needs.diet = {diet[0], diet[1], diet[2], diet[3]};
    for (const auto& [id, n] : eaten)
      for (int k = 0; k < n; ++k) {
        const pb::survival::ItemIndex it = rules.findItem(id);
        if (it != pb::survival::kNoItem)
          pb::survival::addMeal(game->world().player().fatigue, id, rules.item(it).food.hunger, game->world().info().difficulty);
      }
    if (openInv) game->openInventory();
    if (walk || work) game->setScript(walk, work, sprint);
    if (openStation) {
      std::uint32_t id = 0;
      for (const pb::survival::Station& st : game->world().stations())
        if (openDef.empty() || rules.station(st.def).id == openDef) id = st.id;
      if (id) game->openStation(id);
    }
    settings.lastWorld = pb::u8string(pb::u8path(dir).filename());
    saveSettingsNow();
    mode = Mode::Survival;
    logLine("survival: " + dir);
    return true;
  };

  if (creative || !load.empty()) startCreative();
  else if (!survivalName.empty() && survivalError.empty()) {
    const std::string dir = pb::u8string(pb::u8path(worldsDir) / pb::u8path(survivalName));
    std::error_code ec;
    if (std::filesystem::exists(pb::u8path(dir) / "world.json", ec)) startSurvival(dir, nullptr);
    else {
      pb::survival::WorldInfo in;
      in.name = survivalName;
      in.gen.seed = seed ? seed : 1;
      if (!difficulty.empty()) pb::survival::difficultyFromId(difficulty, in.difficulty);
      in.spoilage = pb::survival::defaultSpoilage(in.difficulty);
      startSurvival(dir, &in);
    }
  }

  int frame = 0;
  bool quit = false;
  // --bench N: the last N frames are timed (whole frame, wall clock) and broken down by stage.
  double benchMs = 0, benchMax = 0;
  auto benchT = std::chrono::steady_clock::now();
  struct {
    std::chrono::steady_clock::time_point start;
    pb::SurvivalGame::Perf perf;
    int frames = 0;
    double best = 0;
  } watch;
  while (!quit && (frames < 0 || frame < frames)) {
    if (bench > 0 && mode == Mode::Survival && frames > 0 && frame >= frames - bench) {
      if (frame == frames - bench) game->resetPerf();
      else {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - benchT).count();
        benchMs += ms;
        benchMax = std::max(benchMax, ms);
      }
    }
    benchT = std::chrono::steady_clock::now();
    // Slow stretches go in the log with where the time went, so a report of "it got slow" can be tracked down: every
    // five seconds, if frames took more than twice as long as in the best stretch so far (and under 40 fps).
    if (game && mode == Mode::Survival && !game->loading() && !scripted) {
      const auto nowT = std::chrono::steady_clock::now();
      if (watch.frames == 0) {
        watch.start = nowT;
        watch.perf = game->perf();
      }
      ++watch.frames;
      const double ms = std::chrono::duration<double, std::milli>(nowT - watch.start).count();
      if (ms > 5000) {
        const double avg = ms / watch.frames;
        if (avg > 25 && avg > 2 * watch.best && watch.best > 0) {
          logLine("slow: " + std::to_string(int(1000 / avg)) + " fps (best stretch " + std::to_string(int(1000 / watch.best)) +
                  " fps): " + game->perfReport(game->perf().since(watch.perf)));
        }
        watch.best = watch.best > 0 ? std::min(watch.best, avg) : avg;
        watch.frames = 0;
      }
    } else {
      watch.frames = 0;
      if (!game) watch.best = 0;
    }
    const float dt = scripted ? 1.0f / 60.0f : std::min(GetFrameTime(), 0.1f);
    // Full screen (General > Full screen on/off), in every mode.
    if (!scripted && !pb::bindingInProgress() && pb::actPressed(settings.controls, pb::Act::Fullscreen)) {
      ToggleFullscreen();
      settings.fullscreen = IsWindowFullscreen();
      saveSettingsNow();
    }
    if (mode == Mode::Creative) {
      editor->update(dt);
      if (frame == clickFrame) editor->clickPlace();
    } else if (mode == Mode::Survival) {
      game->update(dt);
    }
    if (!shot.empty() && frame == frames - 1) TakeScreenshot(shot.c_str());
    BeginDrawing();
    if (mode == Mode::Menu) {
      ClearBackground(Color{118, 176, 228, 255});
      rlImGuiBegin();
      ImGui::GetIO().FontGlobalScale = settings.uiScale;
      const pb::MainMenu::Action a = menu.draw();
      rlImGuiEnd();
      EndDrawing();
      if (a == pb::MainMenu::Action::Quit) quit = true;
      else if (a == pb::MainMenu::Action::Creative) startCreative();
      else if (a == pb::MainMenu::Action::NewWorld) startSurvival(menu.worldDir(), &menu.newWorld());
      else if (a == pb::MainMenu::Action::LoadWorld) startSurvival(menu.worldDir(), nullptr);
    } else if (mode == Mode::Creative) {
      editor->draw();
      EndDrawing();
      if (editor->quitRequested() || editor->exitToMenu()) {
        quit = editor->quitRequested();
        if (!fresh) editor->shutdown();
        logLine("parts at exit: " + std::to_string(editor->scene().partCount()));
        editor.reset();
        mode = Mode::Menu;
      }
    } else {
      game->draw();
      EndDrawing();
      if (WindowShouldClose()) quit = true;
      if (quit || game->quitRequested() || game->exitToMenu()) {
        quit = quit || game->quitRequested();
        game->shutdown();
        game.reset();
        saveSettingsNow();
        menu.refresh();
        mode = Mode::Menu;
        if (IsCursorHidden()) EnableCursor();
      }
    }
    ++frame;
  }
  std::size_t parts = 0;
  if (editor) {
    if (!fresh) editor->shutdown();
    parts = editor->scene().partCount();
    editor.reset();
  }
  if (game && bench > 0) {
    const pb::SurvivalGame::Perf& p = game->perf();
    const double n = std::max(1.0, p.frames);
    std::printf("bench: frame %.1f ms avg (%.1f fps), worst %.1f ms over %d frames\n", benchMs / std::max(1, bench - 1),
                1000.0 / std::max(0.01, benchMs / std::max(1, bench - 1)), benchMax, bench - 1);
    std::printf("bench: cpu ms  update %.2f  terrain %.2f  nature %.2f  animals %.2f  builds %.2f  ui %.2f\n",
                p.updateMs / n, p.terrainMs / n, p.natureMs / n, p.creaturesMs / n, p.partsMs / n, p.uiMs / n);
    std::printf("bench: update ms  worst %.1f  chunks %.2f  water %.2f  trim %.2f  features %.2f  moves %.2f  world %.2f  life %.2f\n",
                p.updateWorstMs, p.updTerrainMs / n, p.updWaterMs / n, p.updTrimMs / n, p.updFeaturesMs / n, p.updMoveMs / n, p.updWorldMs / n,
                p.updLifeMs / n);
    std::printf("bench: draws %.0f (terrain %.0f, nature %.0f, animals %.0f, builds %.0f)\n", p.draws / n, p.terrainDraws / n,
                p.natureDraws / n, p.creatureDraws / n, p.partDraws / n);
    std::printf("bench: triangles %.0fk (terrain %.0fk, nature %.0fk, animals %.0fk, builds %.0fk)\n", p.triangles / n / 1000,
                p.terrainTris / n / 1000, p.natureTris / n / 1000, p.creatureTris / n / 1000, p.partTris / n / 1000);
  }
  if (game) {
    parts = game->world().scene().partCount();
    if (walk || work || farmDays >= 0) {
      const pb::survival::Player& pl = game->world().player();
      std::printf("player at %.2f %.2f %.2f\n", pl.pos.x, pl.pos.y, pl.pos.z);
      for (const pb::survival::ItemStack& st : pl.inv.slots)
        if (!st.empty()) std::printf("  %s x%d\n", rules.item(st.item).id.c_str(), st.count);
    }
    for (const auto& v : game->world().vessels()) {
      const pb::DVec3 m = v->middle(), p = game->world().player().pos;
      const pb::DVec3 l = v->toLocal(p);
      std::printf("vessel %u at %.2f %.2f %.2f, %.2f m/s, heading %.2f, %s%s; you at %.2f %.2f %.2f (%.0f %.0f %.0f ticks aboard)%s\n",
                  v->id, m.x, m.y, m.z, v->speed(), v->heading(), v->capsized() ? "capsized" : "upright",
                  v->aground() ? ", aground" : "", p.x, p.y, p.z, l.x / pb::kTickM, l.y / pb::kTickM, l.z / pb::kTickM,
                  game->world().helm() == v->id ? ", at the helm" : "");
    }
    game->shutdown();
    game.reset();
  }
  renderer.shutdown();
  rlImGuiShutdown();
  CloseWindow();
  if (g_log) std::fclose(g_log);
  std::printf("ok: %d frames, %zu parts\n", frame, parts);
  return 0;
}
