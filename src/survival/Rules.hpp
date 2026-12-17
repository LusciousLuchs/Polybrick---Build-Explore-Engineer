// Survival rules: items, workstations, processes, and how construction parts are manufactured. All loaded from
// data/survival; nothing here knows about rendering or input.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/parts/PartLibrary.hpp"
#include "life/Species.hpp"
#include "survival/Needs.hpp"
#include "world/WorldGen.hpp"

namespace pb::survival {

using ItemIndex = std::uint16_t;
using StationIndex = std::uint16_t;
using ProcessIndex = std::uint32_t;
inline constexpr ItemIndex kNoItem = 0xFFFF;
inline constexpr StationIndex kHand = 0xFFFF;  // "made by hand": no station

struct ToolInfo {
  // Tools: axe, pick, shovel, hoe, knife, hammer. Weapons: spear, club, mace, sword, war_axe (melee); bow, sling,
  // slingshot, atlatl (ranged); javelin (thrown: the item is its own ammo, and stacks).
  std::string kind;
  int tier = 0;            // 0 stone or wood, 1 copper, 2 bronze
  float speed = 1;
  int durability = 100;
  // As a weapon (0 or empty: from the kind and tier; see Rules::weapon).
  float damage = 0, reach = 0, swing = 0, stagger = -1, sweep = -1, charge = 0, stamina = 0;
  std::string type;        // damage type id ("cut", "blunt", "pierce")
  // Ranged weapons: what they shoot and how hard.
  std::string ammo;        // ammo kind: "arrow", "shot", "dart", "javelin"
  float draw = 0;          // seconds to full draw
  float launch = 0;        // metres per second at full draw
  float power = 0;         // multiplies the ammo's damage
};

// Something a ranged weapon shoots: arrows for bows, stones for slings.
struct AmmoInfo {
  std::string kind;        // matches ToolInfo::ammo
  float damage = 8;        // at full draw, before the weapon's power
  life::DamageType type = life::DamageType::Pierce;
  float stagger = 0;       // seconds it stuns what it hits
  float recover = 0.5f;    // chance you can pick it up again after it lands or hits
};

// What a strike with the item in hand does to an animal.
struct WeaponStats {
  float damage = 3;              // health taken per hit
  float reach = 2.4f;            // metres
  float swing = 0.55f;           // seconds between swings
  life::DamageType type = life::DamageType::Blunt;
  float stagger = 0;             // seconds a hit stuns the animal: it stops, and an attack it was winding up is lost
  float sweep = 0;               // share of the damage dealt to other animals in the arc in front of you
  float charge = 1;              // multiplies damage against an animal charging at you (set a spear)
  float stamina = 3;             // stamina each swing costs
  // Ranged.
  bool ranged = false;
  std::string ammo;
  float draw = 0, launch = 0, power = 1;
};

// Something worn: on the head or the body.
enum class WornSlot : std::uint8_t { Shield, Head, Body };
inline constexpr int kWornSlots = 3;

struct ArmorInfo {
  WornSlot slot = WornSlot::Body;
  // Share of a blow's damage taken away, by damage type. Bites count as half cut, half pierce; claws as cut;
  // stings as pierce (and the venom goes down with it).
  float cut = 0, blunt = 0, pierce = 0;
  float weight = 0;        // slows you a little and tires you sooner
  float warmth = 0;        // degrees C added to how warm you feel: good in the cold, thirsty work in the heat
  int durability = 200;    // damage it can soak up before it falls apart
  float against(life::DamageType t) const;
};

struct ShieldInfo {
  float block = 0.5f;      // share of a blow from in front that it stops
  float arc = 60;          // degrees either side of where you look that it covers
  float stamina = 0.5f;    // stamina spent per point of damage stopped
  float weight = 2;
  int durability = 200;    // damage it can stop before it breaks
};

struct FoodInfo {
  float hunger = 0, thirst = 0, health = 0;
  float strength = 0;       // drink: how tipsy it makes you (0..100 added; wine 25, ale 15, kvass 5)
  NutrientSet nutrients{};  // what it adds to each food group
  bool nourishes() const { return nutrients[0] + nutrients[1] + nutrients[2] + nutrients[3] > 0; }
};

struct ItemDef {
  std::string id, name, description;
  int stack = 50;
  float fuelSeconds = 0;
  bool isTool = false;
  ToolInfo tool;
  bool isFood = false;
  FoodInfo food;
  bool isAmmo = false;
  AmmoInfo ammo;
  bool isArmor = false;
  ArmorInfo armor;
  bool isShield = false;
  ShieldInfo shield;
  bool wearable() const { return isArmor || isShield; }
  WornSlot wornSlot() const { return isShield ? WornSlot::Shield : armor.slot; }
  // Uses (tools) or damage (armour, shields) before it breaks; 0 for things that don't wear.
  float maxDurability() const {
    return isTool ? float(tool.durability) : isArmor ? float(armor.durability) : isShield ? float(shield.durability) : 0.0f;
  }
  ItemIndex returns = kNoItem;           // what is left after eating or drinking (an empty pot)
  // Spoiling (survival/Spoilage.hpp): days it keeps at 20 C (0: it doesn't spoil); dry foods keep longer in a sealed
  // jar; spoiled cooked food is less likely to make you ill; rotten food turns into rotsTo.
  float shelf = 0;
  bool dry = false, cooked = false;
  ItemIndex rotsTo = kNoItem;
  bool perishable() const { return shelf > 0; }
  // Melting (ice, snow): days a lone piece lasts at 1 C above freezing (10 days at 1 C is a day at 10 C). Freshness is
  // how much is left; it's gone at 0. Pieces kept together last longer (see spoilStacks).
  float melt = 0;
  bool melts() const { return melt > 0; }
  bool wastes() const { return shelf > 0 || melt > 0; }  // has a freshness that runs down
  StationIndex placesStation = kHand;    // placing it puts down this station
  bool placesTerrain = false;
  world::Mat terrain = world::Mat::Air;  // placing it puts down this terrain cell
  std::uint8_t r = 200, g = 200, b = 200;
};

struct StationModel {
  std::string mesh;
  std::uint8_t r = 255, g = 255, b = 255;
};

struct StationDef {
  std::string id, name;
  ItemIndex item = kNoItem;
  int footprint[3] = {3, 3, 3};          // cells: x, z, and height in plates
  bool fuel = false;
  float warmth = 0, radius = 0;
  StationIndex needsNearby = kHand;
  bool hasLight = false;
  std::uint8_t light[3] = {255, 200, 150};
  // A container: slots to keep things in, and how many times longer dry food keeps in it (a sealed jar).
  int slots = 0;
  float dryKeep = 1;
  // An icebox: while there's ice in it, it keeps food at kIceboxC, and its ice melts this many times slower than in
  // the open (0: not an icebox).
  float insulation = 0;
  bool container() const { return slots > 0; }
  // Works only by day under open sky (a drying rack, a salt pan), faster when it's warm and dry.
  bool sun = false;
  std::vector<StationModel> models, modelsLit;
};

struct Amount {
  ItemIndex item = kNoItem;
  int count = 1;
};

// One output of a process: an item, or a construction part in a material.
struct Output {
  ItemIndex item = kNoItem;
  PartIndex part = kNoPart;
  MaterialIndex material = 0;
  int count = 1;
};

struct ProcessDef {
  std::string id, name;
  StationIndex station = kHand;
  std::vector<Amount> inputs;
  std::vector<std::string> tools;        // kinds needed; each wears by one use per batch
  std::vector<Output> outputs;
  float seconds = 1;
  bool isPart = false;                   // generated from manufacturing.json
};

struct ManufacturingRule {
  MaterialIndex material = 0;
  StationIndex station = kHand;
  ItemIndex input = kNoItem;
  float cellsPerItem = 6;
  std::vector<std::string> tools;
  float baseSeconds = 2, secondsPerCell = 0.25f;
};

// A farmed crop (data/survival/crops.json). Sown on a tilled plot from its seed item, it grows a share 1/days each
// day whose mean temperature is in its range while the plot is wet and not worn out, and is killed by a night below
// killBelow unless it overwinters (then it only waits). Ripe, it gives its yields, which include its seed.
struct CropYield {
  ItemIndex item = kNoItem;
  int min = 1, max = 1;
};
struct CropDef {
  std::string id, name, kind;            // kind: grain, root, tuber, bulb, leaf, legume; bush, vine, tree (perennials)
  ItemIndex seed = kNoItem;              // what sows (or plants) it
  int days = 10;                         // days from sowing to ripe (a perennial: to grown and able to bear)
  float tempMin = 5, tempMax = 30;       // daily mean, degrees C
  float killBelow = 0;                   // a night this cold kills it (tender 0, hardy -8, very hardy -12)
  bool overwinters = false;              // never killed by cold: it lies dormant until it's warm enough
  float wetDays = 2;                     // days a watering keeps the plot wet (low 3, medium 2, high 1.5)
  std::vector<CropYield> yields;
  int fertilityTake = 20;                // what a harvest takes from the plot (0..100)
  int fertilityGive = 0;                 // what a legume gives back
  std::string stages[4];                 // feature ids of its four growth stages (data/world/features.json)
  std::uint8_t sowSeasons = 15;          // when to sow (for the help; the temperatures decide)
  std::string sowNote, wildNote;         // "Spring; or autumn as winter wheat", "Wild wheat (grasslands)"
  // Perennials (bushes, vines, fruit trees): the plant stays after picking and sets fruit once a season, in its fruit
  // seasons, once it's grown; the fruit hangs for kRotDays and then drops.
  bool perennial = false;
  std::uint8_t fruitSeasons = 0;         // season bits (spring 1, summer 2, autumn 4, winter 8)
  bool chill = false;                    // sets fruit only after a freezing night since it last bore (apples)
  bool lateFrost = false;                // a freezing night just before its fruit season takes that crop (peaches)
};
using CropIndex = std::uint16_t;
inline constexpr CropIndex kNoCrop = 0xFFFF;

class Rules {
 public:
  // Loads data/survival/{items,stations,processes,manufacturing,crops}.json from `dir`, against a loaded part
  // library.
  bool load(const std::string& dir, const PartLibrary& parts, std::string& errors);

  const PartLibrary& parts() const { return *parts_; }
  const std::vector<ItemDef>& items() const { return items_; }
  const ItemDef& item(ItemIndex i) const { return items_[i]; }
  ItemIndex findItem(const std::string& id) const;
  const std::vector<StationDef>& stations() const { return stations_; }
  const StationDef& station(StationIndex i) const { return stations_[i]; }
  StationIndex findStation(const std::string& id) const;
  const std::vector<ProcessDef>& processes() const { return processes_; }
  const ProcessDef& process(ProcessIndex i) const { return processes_[i]; }
  ProcessIndex findProcess(const std::string& id) const;  // processes_.size() if missing
  const std::vector<ManufacturingRule>& manufacturing() const { return manufacturing_; }
  const std::vector<CropDef>& crops() const { return crops_; }
  const CropDef& crop(CropIndex i) const { return crops_[i]; }
  CropIndex findCrop(const std::string& id) const;
  CropIndex cropForSeed(ItemIndex seed) const;  // the crop this item sows, or kNoCrop

  // The process that makes `part` in `material`, or processes().size() if it can't be made.
  ProcessIndex partProcess(PartIndex part, MaterialIndex material) const;
  // A part's size in cells (studs x studs x plates), which sets its cost.
  static int partCells(const PartDef& d);

  // What digging a terrain cell gives, and what placing an item puts down.
  ItemIndex digItem(world::Mat m) const;

  // Striking with an item (kNoItem: bare hands).
  WeaponStats weapon(ItemIndex item) const;

 private:
  bool loadItems(const std::string& path, std::string& errors);
  bool loadStations(const std::string& path, std::string& errors);
  bool loadProcesses(const std::string& path, std::string& errors);
  bool loadManufacturing(const std::string& path, std::string& errors);
  bool loadCrops(const std::string& path, std::string& errors);

  const PartLibrary* parts_ = nullptr;
  std::vector<ItemDef> items_;
  std::unordered_map<std::string, ItemIndex> itemIds_;
  std::vector<StationDef> stations_;
  std::vector<ProcessDef> processes_;
  std::unordered_map<std::string, ProcessIndex> processIds_;
  std::vector<ManufacturingRule> manufacturing_;
  std::vector<CropDef> crops_;
  std::unordered_map<std::uint64_t, ProcessIndex> partProcesses_;  // (part << 16 | material) -> process
  std::vector<ItemIndex> digItems_;
};

}  // namespace pb::survival
