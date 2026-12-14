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
  std::string kind;        // axe, pick, shovel, knife, hammer, spear
  int tier = 0;            // 0 stone, 1 copper, 2 bronze
  float speed = 1;
  int durability = 100;
  // As a weapon (0: from the kind and tier; see Rules::weapon).
  float damage = 0, reach = 0, swing = 0;
};

// What a strike with the item in hand does to an animal.
struct WeaponStats {
  float damage = 3;              // health taken per hit
  float reach = 2.4f;            // metres
  float swing = 0.55f;           // seconds between swings
  life::DamageType type = life::DamageType::Blunt;
};

struct FoodInfo {
  float hunger = 0, thirst = 0, health = 0;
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
  ItemIndex returns = kNoItem;           // what is left after eating or drinking (an empty pot)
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

class Rules {
 public:
  // Loads data/survival/{items,stations,processes,manufacturing}.json from `dir`, against a loaded part library.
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

  const PartLibrary* parts_ = nullptr;
  std::vector<ItemDef> items_;
  std::unordered_map<std::string, ItemIndex> itemIds_;
  std::vector<StationDef> stations_;
  std::vector<ProcessDef> processes_;
  std::unordered_map<std::string, ProcessIndex> processIds_;
  std::vector<ManufacturingRule> manufacturing_;
  std::unordered_map<std::uint64_t, ProcessIndex> partProcesses_;  // (part << 16 | material) -> process
  std::vector<ItemIndex> digItems_;
};

}  // namespace pb::survival
