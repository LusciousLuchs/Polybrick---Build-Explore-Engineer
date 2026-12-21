// Wildlife species: what each animal is (data/life/species.json) and which behaviours it has. A species is data plus
// behaviour code: the numbers (size, speed, senses, attack, where it lives) come from the file, and its traits switch
// on behaviours written in Ecosystem.cpp (a rabbit freezes and then zig-zags, a bear rears up before it charges, wolves
// hunt as a pack). See docs/SURVIVAL_SPEC.md section 8 and docs/ARCHITECTURE.md section 11. No rendering.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "world/WorldGen.hpp"

namespace pb::life {

using SpeciesIndex = std::uint16_t;
inline constexpr SpeciesIndex kNoSpecies = 0xFFFF;

// How an animal treats the player and other animals.
enum class Temperament : std::uint8_t {
  Skittish,     // runs from anything that might eat it
  Wary,         // keeps its distance from people; may watch from afar
  Defensive,    // peaceful, but fights back and guards its group
  Territorial,  // warns intruders off, then charges
  Predator,     // hunts other animals; dangerous when hungry or cornered
  Hostile,      // attacks people on sight
};
const char* temperamentId(Temperament t);
bool temperamentFromId(const std::string& id, Temperament& out);

// Enemies come for you (or for anyone who comes too close); neutrals leave you alone unless you hurt them or their
// young. The game names them apart, and harder difficulties bring more enemies.
enum class Kind : std::uint8_t { Neutral, Enemy };
const char* kindId(Kind k);
const char* kindName(Kind k);  // "Neutral", "Enemy"
bool kindFromId(const std::string& id, Kind& out);
// The usual kind for a temperament, when the species file doesn't say.
Kind defaultKind(Temperament t);

// When it's up and about; the rest of the day it rests or sleeps.
enum class Schedule : std::uint8_t { Day, Night, Twilight, Always };
const char* scheduleId(Schedule s);
bool scheduleFromId(const std::string& id, Schedule& out);

// What it eats, which sets what it does when it has nothing else to do.
enum class Diet : std::uint8_t { Grazer, Browser, Omnivore, Carnivore };
const char* dietId(Diet d);
bool dietFromId(const std::string& id, Diet& out);

enum class DamageType : std::uint8_t { Blunt, Cut, Pierce, Bite, Claw, Sting };
const char* damageTypeId(DamageType t);
bool damageTypeFromId(const std::string& id, DamageType& out);

// How the blow is dealt: what the animal does with its body (and the renderer shows). A kicker turns its back on you
// first and lashes out with its hind legs; a swiper rears and rakes a paw across; a gorer dips its tusks and throws its
// head up; a pecker jabs with its beak; a buffeter (a swan, a goose) rears with its wings spread and beats with them.
enum class AttackStyle : std::uint8_t { Bite, Swipe, Kick, Gore, Sting, Peck, Buffet };
const char* attackStyleId(AttackStyle s);
bool attackStyleFromId(const std::string& id, AttackStyle& out);

// Behaviours a species switches on. Each is code in Ecosystem.cpp.
enum Trait : std::uint32_t {
  kHerd = 1u << 0,       // lives in a group that follows a leader and flees together
  kPack = 1u << 1,       // hunts as a group, spreading round the prey
  kSentinel = 1u << 2,   // one of the group keeps watch with sharper senses
  kFreeze = 1u << 3,     // holds still when something comes near, bolts when it comes closer
  kZigzag = 1u << 4,     // flees in zig-zags
  kPounce = 1u << 5,     // leaps on small prey from a few metres
  kCharge = 1u << 6,     // charges in a straight line, then breaks off
  kRear = 1u << 7,       // rears up on its hind legs to warn
  kTrumpet = 1u << 8,    // raises its trunk and trumpets to warn
  kStalk = 1u << 9,      // creeps up on prey low and slow before the sprint
  kBurrow = 1u << 10,    // hides under the ground while it rests, bursts out when stepped near
  kAmbush = 1u << 11,    // waits motionless and lunges at whatever passes
  kVenom = 1u << 12,     // its attack poisons
  kBrowseTall = 1u << 13,// eats from the tops of trees
  kKick = 1u << 14,      // kicks out at whatever catches it
  kRoot = 1u << 15,      // digs for roots with its snout
  kForageBushes = 1u << 16, // seeks out berry bushes
  kCurious = 1u << 17,   // follows people at a distance
  kRoar = 1u << 18,      // roars to claim its ground
  kGuardYoung = 1u << 19,// the whole group defends its young
  kHibernate = 1u << 20, // sleeps through the winter, hard to wake
  // Birds (0.21). A species with a flying speed (`fly`) takes to the air to flee, to travel and to roost.
  kSwim = 1u << 21,      // floats on water and paddles; rests and feeds there, out of reach of foxes
  kPerch = 1u << 22,     // lands in trees and on rooftops when it flees, and roosts there at night
  kSteal = 1u << 23,     // swoops on food in your hand and makes off with it (seagulls)
  kHiss = 1u << 24,      // hisses with its wings spread before it comes at you (geese, swans)
  kCrow = 1u << 25,      // the leader (a rooster) crows at dawn
  kFan = 1u << 26,       // the leader (a tom, a peacock) fans its tail and calls when you come near
  kMigrate = 1u << 27,   // gone in winter: it flew south
  kHonk = 1u << 28,      // tame: honks when an enemy comes near you
  kDabble = 1u << 29,    // feeds tail-up on the water
  kGuardNest = 1u << 30, // comes at whoever takes eggs from a nest near it
  kMatriarch = 1u << 31, // a herd's leader is female (elephants)
};
bool traitFromId(const std::string& id, Trait& out);
const char* traitId(Trait t);

struct Attack {
  float damage = 0;           // per hit, to the player's health (0..100) or an animal's health
  float reach = 1.0f;         // metres from the front of its body
  float cooldown = 1.5f;      // seconds between attacks
  float windup = 0.35f;       // seconds from the start of a swing to the hit (you can step back)
  DamageType type = DamageType::Bite;
  AttackStyle style = AttackStyle::Bite;
  float venom = 0;            // extra damage dealt over the next few seconds
  float knock = 0;            // metres per second the blow throws the victim back (the player: before armour and shield)
  float toss = 0;             // ... and up
};

struct SpeciesDrop {
  std::string item;           // an item id in data/survival/items.json
  int min = 1, max = 1;
};

struct SpeciesDef {
  std::string id, name;
  std::string model;          // rig file (art/creatures/models/<name>.rig.json), relative to the game root
  std::array<float, world::kBiomeCount> density{};  // animals per square kilometre, by biome
  int groupMin = 1, groupMax = 1;
  float width = 0.4f, height = 0.5f, length = 0.8f;  // metres: the body box (length along its facing)
  float scaleMin = 0.9f, scaleMax = 1.1f;
  float youngChance = 0;      // chance each non-leader in a group is young (smaller, weaker)
  float health = 20;
  float walk = 1.2f, run = 5.0f;  // metres per second
  float fly = 0;              // metres per second in the air; 0: it can't fly
  float cruise = 10;          // metres above the ground it flies at
  float turn = 4.0f;          // radians per second
  float stepHeight = 0.4f;    // metres it can step up without jumping
  float sight = 20, hearing = 8;  // metres
  float personalSpace = 0;    // defensive and territorial animals: how close is too close
  Temperament temperament = Temperament::Skittish;
  Schedule schedule = Schedule::Day;
  Diet diet = Diet::Grazer;
  std::uint32_t traits = 0;
  Attack attack;
  std::vector<std::string> preyIds, fearsIds;
  std::vector<SpeciesIndex> prey, fears;   // resolved after loading
  float hungerHours = 0;      // predators: hours of game time from fed to hungry
  std::vector<SpeciesDrop> drops;
  float butcherSeconds = 3;
  float regrowDays = 2;       // a killed animal is replaced in its home region after this many game days
  bool bleeds = true;         // false: dust and chips instead of blood
  std::uint8_t blood[3] = {170, 24, 30};   // colour of its blood (insects' is greenish)
  std::uint8_t color[3] = {150, 120, 90};  // main colour, for chips and icons
  std::string warning;        // shown when it warns you ("The bear rears up and growls.")
  Kind kind = Kind::Neutral;
  // Taming: feed it one of these from your hand this many times (rolled per animal) and it's yours.
  std::vector<std::string> tameFoods;  // item ids; empty: it can't be tamed
  int tameMin = 0, tameMax = 0;
  std::string lays;           // tame: the item (an egg) it lays once a day; empty: none
  // Livestock (0.22): young grow up over growDays; a tame adult female gives `milk` into a bucket once in
  // milk.days; `wool` comes off with shears every wool.days (the model's "wool" goes with it until it's grown back).
  float growDays = 6;
  struct Yield {
    std::string item;         // empty: none
    int count = 1;
    float days = 1;
  };
  Yield milk, wool;

  bool has(Trait t) const { return (traits & t) != 0; }
  bool enemy() const { return kind == Kind::Enemy; }
  bool tameable() const { return !tameFoods.empty() && tameMax > 0; }
  bool flies() const { return fly > 0; }
  bool eats(const std::string& item) const;
  // Fights back, and so can defend you once tame.
  bool fighter() const {
    return temperament != Temperament::Skittish && temperament != Temperament::Wary && attack.damage > 0;
  }
};

class SpeciesLibrary {
 public:
  // Loads data/life/species.json.
  bool load(const std::string& path, std::string& errors);
  // Adds a species (tests build libraries by hand); call link() when done.
  SpeciesIndex add(SpeciesDef d);
  bool link(std::string& errors);

  const std::vector<SpeciesDef>& defs() const { return defs_; }
  const SpeciesDef& def(SpeciesIndex i) const { return defs_[i]; }
  SpeciesIndex find(const std::string& id) const;
  std::size_t size() const { return defs_.size(); }

 private:
  std::vector<SpeciesDef> defs_;
  std::unordered_map<std::string, SpeciesIndex> ids_;
};

}  // namespace pb::life
