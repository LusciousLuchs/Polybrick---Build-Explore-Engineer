// A survival world: terrain, natural features, the player's builds, workstations, the player, and time. Every change
// a player can make is an action here that checks the rules and says why it was refused, so the game client (and,
// later, a server) can't step outside them. No rendering, no input.
//
// Units: player positions in metres (feet at y); terrain cells as in world::Terrain; parts in ticks.
#pragma once

#include <array>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <map>
#include <vector>

#include "core/assembly/Scene.hpp"
#include "life/Ecosystem.hpp"
#include "survival/Inventory.hpp"
#include "survival/Needs.hpp"
#include "survival/Rules.hpp"
#include "survival/Sky.hpp"
#include "survival/Spoilage.hpp"
#include "survival/Vessel.hpp"
#include "world/Terrain.hpp"
#include "world/Waves.hpp"

namespace pb::survival {

inline constexpr int kWorldFormatVersion = 1;

struct WorldInfo {
  std::string name = "New world";
  std::string created;            // ISO date, from the client
  std::string game;               // game version that last saved it
  world::WorldSettings gen;
  Difficulty difficulty = Difficulty::Normal;
  float dayMinutes = 20;          // real minutes per day
  int seasonDays = 12;            // days per season (6, 12 or 24 in the menu); a year is four seasons
  Spoilage spoilage = Spoilage::Normal;  // how fast food goes off (Slow by default on Relaxed)
};

struct Result {
  bool ok = false;
  std::string message;            // why not, or what happened
  static Result yes(std::string m = {}) { return {true, std::move(m)}; }
  static Result no(std::string m) { return {false, std::move(m)}; }
};

struct Job {
  ProcessIndex process = 0;
  int batches = 1;                // left, including the one in progress
  float progress = 0;             // seconds into the current batch
  float fresh = 1;                // how fresh the food that went in was: what comes out is as fresh
};

// Finished goods waiting to be collected.
struct Tray {
  std::map<ItemIndex, int> items;
  std::map<ItemIndex, float> fresh;  // food's freshness, where it isn't 1
  std::map<PartKey, int> parts;
  bool empty() const { return items.empty() && parts.empty(); }
  void add(ItemIndex item, int count, float f = 1);  // freshness averages by count
  float freshOf(ItemIndex item) const;
};

struct Station {
  std::uint32_t id = 0;
  StationIndex def = 0;
  std::uint32_t vessel = 0;       // aboard this vessel (cell is then in its lattice's cells), or 0
  world::CellPos cell;            // the footprint's lowest corner
  int rot = 0;                    // quarter turns
  float fuel = 0;                 // seconds left
  bool lit = false;
  std::deque<Job> queue;
  Tray output;
  std::vector<ItemStack> items;   // a container's slots (StationDef::slots)
  double updated = 0;             // world time its food (and tray) last caught up on spoiling
};

// ---- Skills ----
// Five skills rise by doing (see docs/ARCHITECTURE.md): the level, 0..kSkillMax, is the square root of a tenth of the
// experience, so the first levels come quickly and the last take long. What each changes is in SurvivalWorld.
enum class Skill : std::uint8_t { Mining, Farming, Husbandry, Crafting, Survival, Count };
inline constexpr int kSkills = int(Skill::Count);
inline constexpr int kSkillMax = 10;
const char* skillId(Skill s);     // "mining", for saves
const char* skillName(Skill s);   // "Mining"
const char* skillBlurb(Skill s);  // what it rises from and changes, for the Skills page
int skillLevel(float xp);
float skillNextLevelXp(int level);  // experience needed for the next level (the whole of it, from 0)

// ---- Farming ----
// A plot is 2 x 2 studs of earth a hoe has turned (its corner cell is even in x and z, so plots tile), with at most
// one crop growing on it. A crop grows a share of the way to ripe each day the plot is wet and the day's mean
// temperature suits it; it dies in a frost (unless it overwinters), after kDryDaysToDie days dry, or left standing
// long after it ripened. Water within kPlotWaterCells of a low plot keeps it wet on its own; otherwise a pot of water
// wets it for the crop's wetDays. Fertility (0..100) starts from the earth that was turned, drops with each harvest
// (legumes give some back), halves growth and yield when low, and recovers slowly on a fallow plot.
// A perennial (a berry bush, a vine, a fruit tree) grows the same way to grown, then stays: each of its fruit seasons,
// on a wet day that's warm enough, it sets fruit (once a season at most), which hangs for kRotDays and then drops.
// Picking takes the fruit and leaves the plant. Once grown it doesn't die of drought (it just won't set fruit dry),
// but frost kills it like any crop. Apples need a freezing night between crops; a freezing night in the kBlossomDays
// before a peach's or apricot's season takes that crop. A hoe grubs up a perennial that isn't in fruit.
struct Plot {
  world::CellPos cell;            // the lowest x, z corner of its cells; y is the tilled cells' y
  CropIndex crop = kNoCrop;
  float growth = 0;               // 0..1 of the way to ripe
  float water = 0;                // days of water left in the earth
  int dryDays = 0;                // whole days the crop has stood dry
  float fertility = 60;           // 0..100
  int ripeDays = 0;               // days it has stood ripe
  bool dead = false;              // killed by frost, drought or age: harvest it to clear the plot
  bool nearWater = false;         // water close by keeps it wet
  int day = 0;                    // the last whole day it was brought up to (0-based day index)
  bool perennial = false;         // (from the crop) stays after picking and bears in season
  bool fruit = false;             // a perennial with fruit on it
  int fruitedDay = -1;            // the day a perennial last set fruit (-1: never)
  bool chilled = true;            // a perennial has had a freezing night since it last bore
  int blightDay = -1;             // the day a late frost last took a perennial's blossom (-1: never)
  bool bare() const { return crop == kNoCrop; }
  bool grown() const { return crop != kNoCrop && !dead && growth >= 1; }
  bool ripe() const { return grown() && (!perennial || fruit); }  // something to reap or pick
};

struct Player {
  DVec3 pos;                      // metres, at the feet
  float yaw = 0, pitch = 0;
  DVec3 spawn;
  Needs needs;
  Inventory inv;
  int hotbar = 0;
  std::deque<Job> handQueue;
  Tray handOutput;                // hand-made things that didn't fit in the pack
  bool dead = false;
  float poison = 0;               // health still to lose to venom
  float swing = 0;                // seconds until you can strike again
  float draw = -1;                // seconds a bow or sling has been drawn; below 0, not drawing
  std::string killedBy;           // what killed you last ("a bear"), empty for hunger, cold, ...
  FoodFatigue fatigue;            // recent meals by food: the same food again fills you less
  std::array<ItemStack, kWornSlots> worn{};  // shield, helmet, body armour (by WornSlot)
  bool blocking = false;          // shield raised
  DVec3 facing{0, 0, 1};          // where you look, for what a raised shield covers
  float sick = 0;                 // seconds of food poisoning left
  float tipsy = 0;                // drink in you, 0..100: fades over kTipsyFadeSeconds
  float retch = 0;                // seconds until you next lose some of what you've eaten
  std::array<float, kSkills> skills{};  // experience in each skill (by Skill)
};

// An arrow or sling stone in flight, or lying where it came down.
struct Projectile {
  std::uint32_t id = 0;
  DVec3 pos, vel;                 // metres, metres per second
  ItemIndex ammo = kNoItem;
  float damage = 0, stagger = 0;
  life::DamageType type = life::DamageType::Pierce;
  float age = 0;                  // seconds since it was shot, or since it landed
  bool landed = false;
  bool keep = false;              // landed whole: walk over it to pick it up
};

// What the client reports about the player each frame.
struct Activity {
  bool sprinting = false, working = false, swimming = false, sneaking = false;
  std::uint32_t aboard = 0;       // the vessel the player is standing on, if any
};

class SurvivalWorld {
 public:
  static constexpr float kReach = 5.0f;       // metres: how far you can work
  static constexpr double kSafeRadius = 50;   // metres round the spawn point where enemies leave you alone
  double safeRadius = kSafeRadius;            // (tests that need a bear at the spawn turn it off)
  bool freezeLife = false;                    // scripted pictures: animals hold still where they were put
  static constexpr float kPlayerWidth = 0.6f, kPlayerHeight = 1.8f;
  static constexpr int kMaxQueue = 8;

  // Without a species library the world has no animals.
  SurvivalWorld(const Rules& rules, const world::FeatureLibrary& features, WorldInfo info,
                const life::SpeciesLibrary* species = nullptr);
  ~SurvivalWorld();
  SurvivalWorld(const SurvivalWorld&) = delete;
  SurvivalWorld& operator=(const SurvivalWorld&) = delete;

  // A new world: the player stands at the spawn point, at morning.
  void startNew();

  const Rules& rules() const { return rules_; }
  const world::FeatureLibrary& featureLibrary() const { return features_; }
  const WorldInfo& info() const { return info_; }
  const world::WorldGen& gen() const { return gen_; }
  world::Terrain& terrain() { return terrain_; }
  const world::Terrain& terrain() const { return terrain_; }
  Scene& scene() { return scene_; }
  const Scene& scene() const { return scene_; }
  Player& player() { return player_; }
  const Player& player() const { return player_; }
  const std::vector<Station>& stations() const { return stations_; }
  const Station* station(std::uint32_t id) const;

  // ---- Time and climate ----
  double time() const { return time_; }               // seconds since the world began
  void setTime(double t) {
    time_ = t;
    terrain_.setIceYear(snowYear());
  }
  double daySeconds() const { return double(info_.dayMinutes) * 60.0; }
  float timeOfDay() const;                            // 0..1, 0.5 = noon
  int day() const;                                    // 1, 2, ...
  float sunHeight() const;                            // -1..1 (sine of the sun's elevation)
  float noonSunHeight() const;                        // the same at today's noon
  SkyState sky() const;                               // sun, moon and stars now
  Calendar calendar() const;                          // year, season and day
  life::Clock clock() const;                          // the time, for pb_life
  double snowYear() const { return calendar().dayFraction; }  // the day whose snow lies (world/Climate.hpp)
  // A feature's look today (leaves, fruit) from the season and the climate where it stands.
  void seasonLook(world::Feature& f) const;
  float airTemperature(DVec3 posM) const;
  float airTemperatureAt(DVec3 posM, double time) const;
  float fireWarmth(DVec3 posM) const;                 // from lit stations nearby
  // The earth a couple of metres down: the column's yearly mean, with a quarter of the seasons' swing, half a season
  // late. What a cellar is kept at.
  float groundTemperature(DVec3 posM) const;
  float groundTemperatureAt(DVec3 posM, double time) const;

  void tick(float dt, const Activity& act);
  void respawn();

  // ---- Natural features ----
  bool featureAvailable(const world::Feature& f) const;
  // Features of a chunk that are standing (not harvested, or grown back).
  void standingFeatures(std::int64_t cx, std::int64_t cz, std::vector<world::Feature>& out) const;
  bool findFeature(std::uint64_t id, world::Feature& out) const;
  // Can the player harvest it now, and how long does it take?
  Result canHarvest(std::uint64_t featureId, float* seconds = nullptr) const;
  Result harvest(std::uint64_t featureId);

  // ---- Terrain ----
  // Digging. With a tool (a shovel, a pick, an axe on ice) one dig breaks a patch up to kDigSpan x kDigSpan across the
  // face you aim at, one cell deep: the aimed cell and those round it that the same tool digs, that are open on that
  // side and that nothing stands on. By hand, or with `one` (sneaking), just the aimed cell. The time, the tiredness
  // and the wear on the tool grow with the square root of the cells: a full 5x5 costs five single digs.
  static constexpr int kDigSpan = 5;
  std::vector<world::CellPos> digCells(world::CellPos c, Dir face, bool one = false) const;
  Result canDig(world::CellPos c, Dir face, bool one, float* seconds = nullptr,
                std::vector<world::CellPos>* cells = nullptr) const;
  Result dig(world::CellPos c, Dir face, bool one = false);
  // Just the one cell.
  Result canDig(world::CellPos c, float* seconds = nullptr) const { return canDig(c, Dir::PosY, true, seconds); }
  Result dig(world::CellPos c) { return dig(c, Dir::PosY, true); }
  Result canPlaceTerrain(world::CellPos c, int slot) const;
  Result placeTerrain(world::CellPos c, int slot);
  bool waterAt(DVec3 posM) const;

  // ---- Skills ----
  int skillLevel(Skill s) const { return survival::skillLevel(player_.skills[std::size_t(s)]); }
  float skillXp(Skill s) const { return player_.skills[std::size_t(s)]; }
  float skillFraction(Skill s) const { return float(skillLevel(s)) / float(kSkillMax); }  // 0..1
  // Adds experience; the message, if any, says a level was gained ("Farming 3").
  std::string gainSkill(Skill s, float xp);
  // How each skill tells: Mining digs quicker (up to kMiningSpeed more), Farming grows crops a little quicker and
  // reaps more (kFarmingYield) with less taken from the earth, Husbandry tames with fewer feeds (kHusbandryFeeds
  // fewer), Crafting works through hand and station jobs quicker (kCraftingSpeed), Survival gets more from wild
  // plants (kSurvivalDrops) and dries and salts quicker in the sun (kSurvivalSun).
  static constexpr float kMiningSpeed = 0.3f, kFarmingYield = 0.3f, kFarmingGrowth = 0.15f, kHusbandryFeeds = 0.3f,
                         kCraftingSpeed = 0.25f, kSurvivalDrops = 0.3f, kSurvivalSun = 0.25f;

  // ---- Farming (survival/Farming.cpp) ----
  static constexpr int kPlotSpan = 2;
  static constexpr int kPlotWaterCells = 13;    // water this close (and no higher than kPlotWaterRise) keeps a plot wet
  static constexpr int kPlotWaterRise = 4;      // plates above sea level, at most
  static constexpr int kDryDaysToDie = 3;
  static constexpr int kOverripeDays = 4;       // ripe this long and the yield halves ...
  static constexpr int kRotDays = 10;           // ... this long and it's dead (a perennial's fruit drops)
  static constexpr int kBlossomDays = 12;       // a freezing night this close before a late-frost crop's season takes it
  static constexpr float kTillSeconds = 3.0f;   // one plot with a tier-0 hoe
  static constexpr float kReapSeconds = 2.5f;
  static constexpr float kCompostFertility = 25;  // what one compost adds to a plot's fertility
  const std::unordered_map<std::uint64_t, Plot>& plots() const { return plots_; }
  static bool tillable(world::Mat m);           // earth or grass a hoe turns (or has turned)
  // The plot a cell belongs to: its tilled cells, or the layer above them (where the crop stands). Null if none.
  const Plot* plotAt(world::CellPos c) const;
  static std::uint64_t plotKey(std::int64_t x, std::int64_t z);  // of the plot holding cell (x, z)
  // The feature id of the crop standing on a plot (never one of the generator's), and back.
  static std::uint64_t cropFeatureId(std::uint64_t plotKey);
  static bool isCropFeature(std::uint64_t featureId);
  const Plot* plotOfFeature(std::uint64_t featureId) const;
  // Till the ground you aim at (a hoe in the pack): the 2 x 2 plot round it, level, of earth or grass, with nothing
  // built on it and no tree or rock in it; small plants are cleared. Re-tilling a plot with a dead crop clears it.
  Result canTill(world::CellPos c, float* seconds = nullptr) const;
  Result till(world::CellPos c);
  // Sow one seed from a pack slot on the plot you aim at, when the day's mean temperature suits the crop.
  Result canSow(world::CellPos c, int slot) const;
  Result sow(world::CellPos c, int slot);
  // Water the plot from a pot of water in a pack slot (the pot comes back).
  Result canWater(world::CellPos c, int slot) const;
  Result water(world::CellPos c, int slot);
  // Feed the plot from compost in a pack slot: its fertility rises by kCompostFertility, up to 100.
  Result canFertilize(world::CellPos c, int slot) const;
  Result fertilize(world::CellPos c, int slot);
  // Reaping is harvest() on the crop's feature: ripe crops yield, unripe ones say how long, dead ones are cleared.
  // With a sickle in the pack, reaping grain takes the ripe or dead grain on the plots beside it too (a 3 x 3 of
  // plots), a use of the sickle each.
  // What the HUD says about a plot: "Wheat, 4 of 12 days, watered, fertile".
  std::string plotText(const Plot& p) const;
  int cropStage(const Plot& p) const;           // 0..3 (the feature stages)
  // The day's mean (noon and midnight averaged) and low (midnight) at a spot: what crops go by.
  float dailyMeanAt(DVec3 posM, int dayIndex) const;
  float dailyLowAt(DVec3 posM, int dayIndex) const;

  // ---- Stations ----
  // The cells a station would cover.
  void stationBox(StationIndex def, world::CellPos cell, int rot, world::CellPos& lo, world::CellPos& hi) const;
  Result canPlaceStation(int slot, world::CellPos cell, int rot) const;
  Result placeStation(int slot, world::CellPos cell, int rot);
  Result pickUpStation(std::uint32_t id);
  Result addFuel(std::uint32_t id, int slot, int count);
  Result setLit(std::uint32_t id, bool lit);
  Result takeOutput(std::uint32_t id);               // 0 = the hand tray
  // A station hit along a ray (metres), nearest first.
  bool raycastStation(DVec3 originM, DVec3 dirM, double maxM, std::uint32_t& id, double& t) const;
  // Is a lit station of kind `def` within `radius` metres of `posM`?
  bool litNearby(StationIndex def, DVec3 posM, float radius) const;
  DVec3 stationCenter(const Station& s) const;

  // ---- Crafting ----
  // Why a process can or can't be queued at `owner` (0 = by hand) right now; `maxBatches` is how many you could afford.
  Result canQueue(std::uint32_t owner, ProcessIndex p, int batches, int* maxBatches = nullptr) const;
  Result queue(std::uint32_t owner, ProcessIndex p, int batches);
  Result cancel(std::uint32_t owner, std::size_t jobIndex);
  const std::deque<Job>* jobs(std::uint32_t owner) const;
  // Is the station working right now (fuelled, its helper station lit; a sun station by day under open sky)?
  bool stationWorking(const Station& s, std::string* why = nullptr) const;
  // How fast it works: 1 for most; a sun station (drying rack, salt pan) is quicker where it's hot and dry and slower
  // where it's cold or damp (kSunSpeedMin .. kSunSpeedMax).
  float stationSpeed(const Station& s) const;
  static constexpr float kSunSpeedMin = 0.2f, kSunSpeedMax = 2.0f;

  // ---- Food and storage (survival/Spoilage.hpp) ----
  // Food in your pack spoils at the air temperature where you stand. A container keeps it at the air temperature
  // blended towards the ground's by how buried it is: its middle at least 1 m below the ground, with 1 m of earth or
  // bricks over it, is a proper cellar.
  // An icebox (StationDef::insulation) keeps food at kIceboxC while it holds ice, which melts slowly; ice and snow in
  // your pack melt above freezing (ItemDef::melt).
  Keeping packKeeping() const;
  Keeping keeping(const Station& s) const;
  float storageTemperature(const Station& s) const;
  // 0 out in the open .. 1 a proper cellar: being below the ground counts for half, earth or bricks over it for the
  // rest.
  float burial(const Station& s) const;
  // Nothing over it, so the sun beats down on it by day (kSunWarmC warmer with the sun overhead). Any roof shades it.
  bool underSky(const Station& s) const;
  static constexpr float kSunWarmC = 8;
  const std::vector<ItemStack>* contents(std::uint32_t station) const;
  // Moving things between your pack and a container in reach. count 0: the whole stack.
  Result store(std::uint32_t station, int packSlot, int count = 0);
  Result retrieve(std::uint32_t station, int slot, int count = 0);
  Result storeAll(std::uint32_t station, bool foodOnly);
  Result takeAll(std::uint32_t station);
  Result moveInContainer(std::uint32_t station, int from, int to);
  // Brings a container's (or a station tray's) food up to now, as if it had been ticking all along.
  void catchUp(std::uint32_t station);
  static constexpr float kCatchUpSeconds = 10;        // containers catch up this often while the world runs
  static constexpr double kCellarDepthM = 1.0;        // its middle this far below the ground ...
  static constexpr double kCellarCoverM = 1.0;        // ... and this much earth or bricks over it: a proper cellar

  // ---- Eating and drinking ----
  // How much the food in a slot would fill you now (1 = fully, down to 0.25 when you're tired of it).
  float variety(ItemIndex item) const;
  Result consume(int slot);
  Result drinkWater();                                 // from water within reach
  Result fillPot(int slot);
  // Frozen water within reach, with no hole cut in it (so you know why you can't drink).
  bool frozenNearby() const;

  // ---- Building ----
  Result canPlacePart(const PartInstance& p) const;
  Result placePart(PartInstance p);                    // takes the part from the bin; p.id is assigned
  Result dismantle(PartId id);

  // ---- Vessels (survival/Vessel.hpp) ----
  // A hull built from bricks becomes a vessel when you use its rudder: everything joined to the rudder, and the
  // workstations standing on it, float off together. It must reach the water. Its parts then sit in a lattice of its
  // own, so you build on it (and pick bits off it) as anywhere else.
  static constexpr int kMaxVesselParts = 6000;
  static constexpr double kMaxVesselM = 80;           // metres across, at most
  static constexpr double kVesselActiveM = 320;       // vessels further than this from you wait where they are
  static constexpr double kCrewKg = 80;               // you, pressing on a deck
  const std::vector<std::unique_ptr<Vessel>>& vessels() const { return vessels_; }
  Vessel* vessel(std::uint32_t id);
  const Vessel* vessel(std::uint32_t id) const;
  Result canLaunch(PartId rudder) const;
  Result launch(PartId rudder, std::uint32_t* vesselId = nullptr);
  Result canPlacePartOn(std::uint32_t vessel, const PartInstance& p) const;   // p in the vessel's ticks
  Result placePartOn(std::uint32_t vessel, PartInstance p);
  Result dismantleFrom(std::uint32_t vessel, PartId id);
  // A workstation on a vessel's deck (cell in its lattice's cells).
  Result canPlaceStationOn(std::uint32_t vessel, int slot, world::CellPos cell, int rot) const;
  Result placeStationOn(std::uint32_t vessel, int slot, world::CellPos cell, int rot);
  // The helm: take it at a vessel's rudder, then say each frame what you ask of it; leaving centres the tiller and
  // stops the oars (set sails stay set).
  Result takeHelm(std::uint32_t vessel);
  void leaveHelm();
  std::uint32_t helm() const { return helm_; }
  void steer(const Helm& h);
  // Where the one at the helm stands (world metres, feet), just forward of the rudder.
  bool helmSpot(std::uint32_t vessel, DVec3& feet) const;
  Result toggleAnchor(std::uint32_t vessel);
  Result rightVessel(std::uint32_t vessel);          // capsized: set it upright again
  // The nearest vessel part along a ray (world metres); the hit is in the vessel's ticks.
  bool raycastVessel(DVec3 originM, DVec3 dirM, double maxM, std::uint32_t& vessel, RayHit& hit) const;
  // Is a vessel's hull (or a workstation aboard) in this box (world metres; a body: tested as the same size stood
  // upright on the vessel's deck, turning and heeling with it)? `top`: the highest top among what was hit (world
  // metres), and `vessel` which one.
  bool vesselSolid(DVec3 lo, DVec3 hi, double* top = nullptr, std::uint32_t* vesselId = nullptr) const;
  // The vessel you'd be standing on or in at this point (world metres, your feet): one with something of it under
  // the point within `depthM`, the point being over its bottom. 0 if none.
  std::uint32_t vesselUnder(DVec3 feet, double depthM = 2.5) const;
  // The wind now (metres per second, level): the world's prevailing wind, swinging slowly, stronger when the sea is
  // rough, with gusts.
  DVec3 wind() const { return windAt(time_); }
  DVec3 windAt(double t) const;
  const world::Waves& waves() const { return waves_; }

  // ---- Wildlife ----
  life::Ecosystem* life() { return life_.get(); }
  const life::Ecosystem* life() const { return life_.get(); }
  const life::Habitat& habitat() const { return habitat_; }  // the world as the animals see it
  // Strike an animal with what's in your hand, along a ray from your eye.
  Result canStrike(std::uint32_t creature, DVec3 eye, DVec3 dir) const;
  // Ranged weapons (bow, sling): hold to draw, let go to shoot along `dir` from `eye`. A longer draw shoots harder and
  // further, up to full draw. Shots fly under gravity and hit animals, the ground and anything built.
  Result canDraw() const;                              // a ranged weapon in hand, something to shoot, ready
  Result drawWeapon(float dt);                         // keep drawing (starts a draw if there is none)
  float drawFraction() const;                          // 0..1 of a full draw; 0 when not drawing
  Result loose(DVec3 eye, DVec3 dir);                  // shoot what's drawn
  void cancelDraw() { player_.draw = -1; }
  int ammoSlot() const;                                // the pack slot of the best ammo for what's in hand; -1: none
  const std::vector<Projectile>& projectiles() const { return projectiles_; }
  // Spent shots lying whole: aim at one (nearest along the ray, within maxT) and pick it up.
  std::uint32_t raycastProjectile(DVec3 eye, DVec3 dir, double maxT, double& t) const;
  Result pickUp(std::uint32_t projectile);
  // Arrows, darts and javelins stuck in an animal: you get them back when you butcher it.
  int lodgedIn(std::uint32_t creature) const;
  static constexpr float kGravity = 9.8f;
  static constexpr float kPickupRange = 1.6f;          // metres: walk this close to a spent arrow to pick it up
  static constexpr float kLandedSeconds = 300;         // spent arrows lie this long
  Result strike(std::uint32_t creature, DVec3 eye, DVec3 dir);
  // Butcher a carcass (needs a knife) for meat, hide and bone.
  Result canButcher(std::uint32_t creature, float* seconds = nullptr) const;
  Result butcher(std::uint32_t creature);
  // Feed the animal you aim at from your hand: to tame it, or to heal one of yours. Uses one of what you hold.
  static constexpr float kFeedReach = 3.5f;   // metres from you to its middle
  Result canFeed(std::uint32_t creature) const;
  Result feed(std::uint32_t creature);
  // Your animals.
  bool isPet(std::uint32_t creature) const;
  Result setPetStay(std::uint32_t creature, bool stay);
  Result renamePet(std::uint32_t creature, const std::string& name);
  Result releasePet(std::uint32_t creature);
  Result collectEggs(std::uint32_t creature);          // the eggs a tame bird has laid, into your pack
  // Livestock: with a bucket in hand, milk one of your cows, goats or ewes (an adult female, once a milking
  // period); with shears in hand, shear one of your sheep or llamas (once its fleece is back). Husbandry gives
  // more of both (kHusbandryYield). Shearing wears the shears.
  static constexpr float kHusbandryYield = 0.5f;
  Result canMilk(std::uint32_t creature) const;
  Result milk(std::uint32_t creature);
  Result canShear(std::uint32_t creature) const;
  Result shear(std::uint32_t creature);
  Result callPets();                           // every one within 80 m comes to you
  // ---- What you wear ----
  // Put on the armour or shield in a pack slot; what was worn there goes back where it came from.
  Result putOn(int slot);
  Result takeOff(WornSlot s);  // back into the pack
  const ItemStack& worn(WornSlot s) const { return player_.worn[std::size_t(s)]; }
  float protection(life::DamageType t) const;  // share of a blow your armour takes away, all of it together
  float load() const;                          // weight worn: armour and shield
  float wornWarmth() const;                    // degrees C your armour adds
  float speedScale() const;                    // heavy armour, or a raised shield, slows you
  // Raise (or lower) the shield, facing where you look. A raised shield stops a share of blows from in front, for
  // stamina, and shoves the attacker back; you can't strike or draw behind it.
  Result canBlock() const;
  void setBlocking(bool on, DVec3 facing);
  static constexpr float kMaxProtection = 0.85f;
  // Hits since the last call (animals on animals, animals on you, you on animals), for effects.
  std::vector<life::HitEvent> takeHits();
  std::vector<life::Notice> takeNotices();

  // ---- Saving ----
  // A world is a folder: world.json, terrain.json and build.pbb.
  bool save(const std::string& dir, std::string& errors);
  bool load(const std::string& dir, std::string& errors);
  static bool readInfo(const std::string& dir, WorldInfo& out, double* time, std::string& errors);

  // The ground parts stand on: terrain plus stations (solid, no studs).
  const Ground& ground() const { return ground_; }

 private:
  class WorldGround : public Ground {
   public:
    explicit WorldGround(const SurvivalWorld& w) : w_(w) {}
    bool intersects(const TickBox& box) const override;
    bool studAt(IVec3 pos) const override { return w_.terrain_.studAt(pos); }
    void studsNear(const TickBox& box, const std::function<void(IVec3)>& f) const override {
      w_.terrain_.studsNear(box, f);
    }
    bool raycast(DVec3 origin, DVec3 dir, double maxT, double& t, Dir& face) const override;

   private:
    const SurvivalWorld& w_;
  };

  // The world as animals see it.
  class WorldHabitat : public life::Habitat {
   public:
    explicit WorldHabitat(const SurvivalWorld& w) : w_(w) {}
    double groundY(double x, double z) const override;
    bool water(double x, double z) const override;
    world::Biome biome(double x, double z) const override;
    bool blocked(DVec3 lo, DVec3 hi) const override;
    bool findFood(Food f, DVec3 near, double radius, DVec3& at) const override;
    double waterY(double, double) const override { return 0.0; }  // the sea (and every lake) lies at y = 0
    bool findPerch(DVec3 near, double radius, DVec3& at) const override;
    void forget() const { features_.clear(); }
    void forgetChunk(std::uint64_t key) const { features_.erase(key); }

   private:
    const std::vector<world::Feature>& features(std::int64_t cx, std::int64_t cz) const;
    const SurvivalWorld& w_;
    mutable std::unordered_map<std::uint64_t, std::vector<world::Feature>> features_;
  };

  class VesselWorld : public VesselEnv {
   public:
    explicit VesselWorld(const SurvivalWorld& w) : w_(w) {}
    void water(double x, double z, float& swell, DVec3& current) const override;
    double surface(double x, double z, double t, float swell) const override;
    double ground(double x, double z, double nearY) const override;
    bool blocked(DVec3 p) const override;
    DVec3 wind(double t) const override { return w_.windAt(t); }

   private:
    const SurvivalWorld& w_;
  };

  Station* stationMut(std::uint32_t id);
  // Stations aboard a vessel count towards its weight: call after they change.
  void refreshVessel(Vessel& v);
  bool boxHitsStationOn(std::uint32_t vessel, const TickBox& ticks, std::uint32_t except = 0) const;
  void updateVessels(float dt);
  bool cellBlocked(world::CellPos c, bool checkPlayer, std::string* why) const;
  // What stands in or on cells lo..hi (inclusive), gathered once so many cells can be checked against it.
  struct Blockers {
    std::vector<TickBox> parts;
    std::vector<world::Feature> features;
  };
  void gatherBlockers(world::CellPos lo, world::CellPos hi, Blockers& out) const;
  bool blockedBy(const Blockers& b, world::CellPos c, std::string* why) const;  // a part, a station or a feature
  float digSeconds(world::Mat m, std::string* why = nullptr) const;  // one cell with the best tool, before tiredness
  bool boxHitsStation(const TickBox& ticks, std::uint32_t except = 0) const;
  TickBox stationTicks(const Station& s) const;
  bool inReach(DVec3 posM) const;
  void advance(std::deque<Job>& q, Tray& out, float dt, bool working, bool toPack);
  float wearAmount() const { return difficultyRules(info_.difficulty).toolWear; }
  std::uint64_t rollSeed(std::uint64_t a, std::uint64_t b) const;

  const Rules& rules_;
  const world::FeatureLibrary& features_;
  WorldInfo info_;
  world::WorldGen gen_;
  world::Terrain terrain_;
  WorldGround ground_;
  Scene scene_;
  Player player_;
  std::vector<Station> stations_;
  std::uint32_t nextStation_ = 1;
  world::Waves waves_;
  std::vector<std::unique_ptr<Vessel>> vessels_;
  std::uint32_t nextVessel_ = 1;
  std::uint32_t helm_ = 0;            // the vessel whose helm you hold
  std::uint32_t aboard_ = 0;          // the vessel you stand on (from the client)
  VesselWorld vesselWorld_;
  mutable std::array<world::Feature, 8> foundFeatures_{};  // findFeature's last answers
  mutable std::size_t foundNext_ = 0, foundCount_ = 0;
  std::unordered_map<std::uint64_t, double> harvested_;  // feature id -> time it was harvested
  std::unordered_map<std::uint64_t, Plot> plots_;        // by plotKey
  std::vector<std::array<std::uint16_t, 4>> cropDefs_;   // each crop's stage feature defs (by CropIndex)
  void updatePlots();                                    // brings every plot up to today
  void cropFeature(const Plot& p, world::Feature& out) const;
  void setPlotCells(const Plot& p);                      // the plot's cells to tilled, wet or dry
  void dropPlot(std::uint64_t key);                      // tilled no more (dug out, buried)
  Result canReap(std::uint64_t featureId, float* seconds) const;
  Result reap(std::uint64_t featureId);
  void reapPlot(std::uint64_t key, std::map<ItemIndex, int>& got, bool& over, std::string& levelUp);
  // How many plots beside this one a sickle in the pack would take with it (their keys appended to `keys`).
  int sickleNeighbours(const Plot& p, std::vector<std::uint64_t>* keys) const;
  // Why a grown perennial has no fruit on it today ("bears in autumn", "needs a freezing night before it bears again").
  std::string perennialNote(const Plot& p) const;
  double time_ = 0;
  std::uint64_t rolls_ = 0;                              // harvest counter, for drop rolls
  std::unique_ptr<life::Ecosystem> life_;
  WorldHabitat habitat_;
  std::vector<life::HitEvent> hits_;
  std::vector<life::Notice> notices_;
  std::vector<Projectile> projectiles_;
  std::unordered_map<std::uint32_t, std::map<ItemIndex, int>> lodged_;  // by creature
  std::uint32_t nextProjectile_ = 1;
  void updateProjectiles(float dt);
  void guard(life::HitEvent& h);  // a blow on the player: the shield, then armour, take their share
  float habitatRefresh_ = 0;
  float packSpoil_ = 0, containerSpoil_ = 0;          // seconds since the pack and containers last spoiled
  float storageTemperatureAt(const Station& s, double time, float burial, bool underSky) const;
  int digToolSlot(world::Mat m) const;  // the pack slot of the tool that digs it best (-1: none)
  void catchUp(Station& s);
  void spoilTray(Tray& t, const Keeping& k, double days);
  void spoil(float dt);
};

}  // namespace pb::survival
