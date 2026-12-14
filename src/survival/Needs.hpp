// Player needs (health, hunger, thirst, stamina, warmth) and the difficulty presets that set how hard they bite.
// The design goal (SURVIVAL_SPEC 11): needs push you to build infrastructure, without constantly interrupting building.
#pragma once

#include <string>

namespace pb::survival {

enum class Difficulty { Relaxed, Normal, Demanding };
const char* difficultyName(Difficulty d);
const char* difficultyId(Difficulty d);
bool difficultyFromId(const std::string& id, Difficulty& out);

struct DifficultyRules {
  float hungerMinutes;    // real minutes from full to empty, at rest
  float thirstMinutes;
  float starveDamage;     // health per real minute while starving or parched
  float coldDamage;       // health per real minute while freezing
  float regenPerMinute;   // health regained per minute while fed, watered and warm
  float toolWear;         // durability used per use
  bool keepInventory;     // on death
  float coldRate;         // how fast warmth falls per degree below comfortable, per minute
  float creatureDamage;   // multiplies what animals' attacks do to you
  float creatureHealth;   // multiplies every wild animal's health
  float enemySpawns;      // multiplies how many enemies live in a region
};
const DifficultyRules& difficultyRules(Difficulty d);

struct Needs {
  float health = 100, hunger = 100, thirst = 100, stamina = 100;
  float warmth = 100;     // 100 = comfortable; 0 = freezing
  bool alive() const { return health > 0; }
};

// What the player is exposed to and doing this frame.
struct Exposure {
  float airC = 15;        // air temperature where the player stands
  float fireC = 0;        // extra warmth from lit fires nearby
  bool sprinting = false;
  bool working = false;   // harvesting, digging, crafting by hand
  bool swimming = false;
};

// Felt temperature: air plus nearby fires, less a chill while wet.
float feltTemperature(const Exposure& e);
void updateNeeds(Needs& n, Difficulty d, const Exposure& e, float dtSeconds);

}  // namespace pb::survival
