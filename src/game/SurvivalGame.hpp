// Survival mode: you, in first person, in a generated world. Walk, gather, dig, craft at workstations, build with the
// parts you made, and keep yourself fed, watered and warm. The rules live in survival::SurvivalWorld; this class is
// input, camera, physics, drawing and the interface.
#pragma once

#include "app/ControlsInput.hpp"
#include "game/Walker.hpp"

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/Settings.hpp"
#include "app/Updater.hpp"
#include "compat/raylib.hpp"
#include "editor/Placer.hpp"
#include "render/BrickRenderer.hpp"
#include "render/CreatureRenderer.hpp"
#include "render/HeldRenderer.hpp"
#include "render/SkyRenderer.hpp"
#include "render/HitEffects.hpp"
#include "render/NatureRenderer.hpp"
#include "render/TerrainRenderer.hpp"
#include "render/WaterRenderer.hpp"
#include "survival/SurvivalWorld.hpp"

struct ImDrawList;
struct ImVec2;

namespace pb {

struct SurvivalPaths {
  std::string gameRoot, worldDir, settingsFile;
};

class SurvivalGame {
 public:
  SurvivalGame(const survival::Rules& rules, const world::FeatureLibrary& features, BrickRenderer& renderer,
               Settings& settings, Updater& updater, SurvivalPaths paths, std::unique_ptr<survival::SurvivalWorld> world);
  ~SurvivalGame();
  SurvivalGame(const SurvivalGame&) = delete;
  SurvivalGame& operator=(const SurvivalGame&) = delete;

  void update(float dt);
  void draw();
  bool exitToMenu() const { return exitToMenu_; }
  bool quitRequested() const { return quit_; }
  bool save(std::string* error = nullptr);  // the world, to its folder
  void shutdown();                          // saves and releases the GPU

  // ---- Test hooks ----
  survival::SurvivalWorld& world() { return *world_; }
  void setLook(float yaw, float pitch) { walk_.yaw = yaw; walk_.pitch = pitch; }
  void setTimeOfDay(float t);
  void setNoInput(bool v) { noInput_ = v; }  // scripted runs: ignore the real mouse and keyboard
  void setScript(bool walk, bool work, bool sprint = false) {  // hold W (and Shift) / the left button
    scriptWalk_ = walk;
    scriptWork_ = work;
    scriptSprint_ = sprint;
  }
  void setScriptBlock(bool on) { scriptBlock_ = on; }                                  // hold Block
  void setScriptGod(bool on) { scriptGod_ = on; }                                      // can't be hurt
  // At a vessel's helm in a scripted run: row (-1..1), the tiller (-1..1) and the sails, held the whole run.
  void setScriptHelm(float row, float rudder, bool sails) {
    scriptHelm_ = true;
    scriptRow_ = row;
    scriptRudder_ = rudder;
    scriptSails_ = sails;
  }
  void setPoseOverride(float attack) { creatures_.poseOverride = attack; }              // animals held mid-attack
  void openInventory() { showInventory_ = true; }
  void openStation(std::uint32_t id) { stationWindow_ = id; }
  bool loading() const { return loading_; }

  // Where a frame's time goes (milliseconds of CPU, draw calls, triangles), averaged since the last reset.
  struct Perf {
    double frames = 0, updateMs = 0, terrainMs = 0, natureMs = 0, creaturesMs = 0, partsMs = 0, uiMs = 0;
    double terrainDraws = 0, natureDraws = 0, creatureDraws = 0, partDraws = 0, draws = 0, triangles = 0;
    double terrainTris = 0, natureTris = 0, creatureTris = 0, partTris = 0;
    // The update split into its steps.
    double updTerrainMs = 0, updWaterMs = 0, updTrimMs = 0, updFeaturesMs = 0, updMoveMs = 0, updWorldMs = 0,
           updLifeMs = 0;
    double updateWorstMs = 0;  // the slowest single update (since the world opened, not per stretch)
    Perf since(const Perf& o) const;  // this minus an earlier reading
  };
  // Running totals since the world opened (or since resetPerf).
  const Perf& perf() const { return perf_; }
  void resetPerf() { perf_ = {}; statsBase_ = {}; }
  // One line for the log: per-frame figures for a stretch of frames, and what's in the world now.
  std::string perfReport(const Perf& stretch) const;

 private:
  enum class TargetKind { None, Terrain, Part, Station, Feature, Water, Creature, Carcass, Spent, VesselPart };
  struct Target {
    TargetKind kind = TargetKind::None;
    world::CellPos cell;        // terrain
    Dir face = Dir::PosY;       // terrain
    PartId part = 0;
    std::uint32_t station = 0;
    world::Feature feature;
    std::uint32_t creature = 0;
    std::uint32_t spent = 0;    // an arrow, dart or javelin lying where it landed
    std::uint32_t vessel = 0;   // VesselPart: the vessel; `part` is in its scene, `face` and `local` (ticks) in its lattice
    DVec3 local;
    double distance = 0;        // metres
    DVec3 point;                // metres
  };

  // Frame steps
  void updateLook(float dt);
  void updateMovement(float dt);
  void updateTarget();
  void updateActions(float dt);
  void updateFeatures();
  float natureDistance() const;  // metres: trees and rocks are drawn this far
  void updateLife(float dt);
  void updateHelm(float dt);       // at a vessel's helm: the keys row, steer and set sails
  void say(std::string s, bool bad = false);

  // Physics
  bool solidBox(DVec3 lo, DVec3 hi, double* topOut = nullptr) const;
  bool inWater(DVec3 p) const;

  // Drawing
  // Moves the renderer's floating origin to the chunk the eye is in (BrickRenderer::setOrigin). Call before drawing.
  void placeOrigin();
  // The camera, relative to the renderer's origin.
  foundry::compat::Camera3D camera() const;
  DVec3 eye() const;
  DVec3 forward() const;
  Lighting lighting() const;
  void drawWorld();
  // Vessels: where a vessel's lattice is drawn (its turn, and its origin relative to the renderer's).
  foundry::compat::Matrix vesselFrame(const survival::Vessel& v) const;
  void drawVessels();
  void drawVesselLids();                             // keeps the sea's surface out of their insides; before the water
  // A workstation from the hand aimed at a vessel's deck: which vessel, and the cell in its lattice.
  bool vesselStationGhost(std::uint32_t& vessel, world::CellPos& cell) const;
  std::string helmStatus() const;
  void drawCreatures(foundry::compat::Vector3 cam, foundry::compat::Vector3 fwd);
  void drawProjectiles();                            // arrows and sling stones, flying or lying
  void drawHeld();                                   // what's in your hand, in first person, with its swing
  void weaponTooltip(survival::ItemIndex item) const;
  int ammoCount(const std::string& kind) const;      // in the pack
  void drawHud();
  void drawHotbar();
  void drawNeeds();
  void drawDiet();
  void drawSkills();
  void drawShield();                                                 // the shield you wear, down or raised
  void drawWorn();                                                   // the inventory's shield, helmet and body slots
  void wearTooltip(survival::ItemIndex item, float durability) const;                                   // the diet section of the inventory
  void foodTooltip(survival::ItemIndex item) const;  // what a food gives, and how well it fills you now
  void drawMessages();
  void drawInventory();
  void drawStationWindow();
  void drawContainerWindow(const survival::Station& st);
  // One item slot as a button: its colour, name, count, durability or freshness bar, and a tooltip. Returns true when
  // left-clicked; `rightClicked` says if it was right-clicked. `k` is where it's kept, for how fast food spoils there.
  // pieces: how much ice and snow is kept with it (melting is slower in a heap); 0 for the stack's own count.
  bool slotButton(const survival::ItemStack& st, float box, bool held, const survival::Keeping& k, bool* rightClicked = nullptr,
                  int pieces = 0);
  void freshBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float fresh, bool melting = false) const;
  void drawPetWindow();
  void drawAnimalNames();
  std::string foodList(const life::SpeciesDef& d) const;
  // The animal you mean: the one under the crosshair, else the nearest one close in front of you that `want` accepts
  // (small animals are hard to aim at). 0 if none.
  std::uint32_t animalInFront(const std::function<bool(const life::Creature&)>& want) const;  // "berries or roasted berries"
  void drawPause();
  void drawDeath();
  void drawLoading();
  void drawHelp();
  void drawStats();
  bool processRow(std::uint32_t owner, survival::ProcessIndex p, int id);
  void drawQueue(std::uint32_t owner);
  void itemSwatch(survival::ItemIndex item, float size);
  std::string itemLabel(survival::ItemIndex item) const;

  // Building
  void selectPart(PartIndex p, MaterialIndex m);
  bool stationGhost(world::CellPos& cell) const;

  const survival::Rules& rules_;
  const world::FeatureLibrary& features_;
  BrickRenderer& r_;
  Settings& settings_;
  Updater& updater_;
  SurvivalPaths paths_;
  std::unique_ptr<survival::SurvivalWorld> world_;
  TerrainRenderer terrain_;
  WaterRenderer water_;
  NatureRenderer nature_;
  CreatureRenderer creatures_;
  HeldRenderer held3d_;
  SkyRenderer sky_;
  const SkyRenderer::Constellation* stars_ = nullptr;  // the constellation you're looking at, at night
  HitEffects effects_;

  // Camera and body
  Walker walk_;          // the body: the same walking as in creative
  PlayerControls pc_;    // the player's bindings
  float hurtFlash_ = 0, hitMarker_ = 0, lifeTime_ = 0;
  float shieldUp_ = 0, shieldJolt_ = 0;         // 0..1: how far the shield is raised; a blow on it
  bool drawWarned_ = false;                     // said why a bow can't draw, until the button is let go
  bool blockWarned_ = false;                    // said why the shield can't go up, until Block is let go
  bool scriptBlock_ = false, scriptGod_ = false;
  Perf statsBase_;  // the F3 figures count from here
  float trimClock_ = 0;
  DVec3 hurtFrom_;

  // Features near the player, by chunk
  std::unordered_map<std::uint64_t, std::vector<world::Feature>> featureCache_;
  float featureRefresh_ = 0;
  int lookDay_ = -1;                       // the day the loaded features' leaves and fruit are for
  std::vector<std::uint64_t> lookQueue_;   // chunks still to catch up with a new day

  // Aim and work
  Target target_;
  float work_ = 0, workNeeded_ = 0;
  std::string workKey_;
  std::string targetText_, targetWhy_, targetHint_;
  std::vector<world::CellPos> digArea_;  // the cells a dig at the aimed cell would break (outlined)
  bool tilling_ = false;                 // a hoe in hand over earth: Work tills the plot (digArea_) instead of digging
  unsigned targetColour_ = 0xEBFFFFFFu;  // ImU32 of the aim text

  // Building mode
  bool buildMode_ = false;
  PartIndex buildPart_ = kNoPart;
  MaterialIndex buildMaterial_ = 0;
  HeldGroup held_;
  PlacementTry ghost_;
  std::uint32_t ghostVessel_ = 0;     // the ghost is in this vessel's lattice (0: the world's)
  int leadCycle_ = 0;
  int stationRot_ = 0;

  // Interface
  bool hideHud_ = false;  // General > Hide the interface
  bool showInventory_ = false, showHelp_ = false, showStats_ = false, paused_ = false, showSettings_ = false,
       settingsChanged_ = false;
  std::uint32_t stationWindow_ = 0;
  std::uint32_t petWindow_ = 0;       // the card of one of your animals
  char petName_[32] = "";
  bool petRelease_ = false;           // asking: set it free?
  int heldSlot_ = -1;                 // inventory slot picked up for moving
  int partMaterialTab_ = 0;
  char partSearch_[48] = "";
  struct Message {
    std::string text;
    float age = 0;
    bool bad = false;
  };
  std::deque<Message> messages_;

  bool loading_ = true;
  float loadTime_ = 0;
  float autosave_ = 0;
  bool exitToMenu_ = false, quit_ = false, noInput_ = false, shutDown_ = false, scriptWalk_ = false, scriptWork_ = false,
       scriptSprint_ = false;
  float frameTime_ = 0;
  Perf perf_;
  // The 3D view at a lower resolution (Settings > 3D resolution), stretched to the window.
  foundry::compat::RenderTexture2D scaled_{};
  int scaledW_ = 0, scaledH_ = 0;
  // Running slowly: a hint about the quality setting, once.
  float slowTime_ = 0, slowWatch_ = 0;
  bool slowHinted_ = false;

  // Vessels
  std::uint32_t aboard_ = 0;          // the vessel you stand on (or in), carried along with it
  bool scriptHelm_ = false, scriptSails_ = false;
  float scriptRow_ = 0, scriptRudder_ = 0;
  float helmRudder_ = 0;              // the tiller, easing towards where the keys put it
  float oarPhase_ = 0;                // the oars' stroke, for drawing
  struct Lid {
    foundry::compat::Mesh mesh{};
    std::uint32_t revision = 0;
    bool has = false;
  };
  std::unordered_map<std::uint32_t, Lid> lids_;
  foundry::compat::Material lidMat_{};
  bool lidMatReady_ = false;
};

}  // namespace pb
