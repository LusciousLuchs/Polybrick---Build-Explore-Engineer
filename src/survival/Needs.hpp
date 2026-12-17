// Player needs (health, hunger, thirst, stamina, warmth, and the four food groups of the diet) and the difficulty
// presets that set how hard they bite. The design goal (SURVIVAL_SPEC 11): needs push you to build infrastructure,
// without constantly interrupting building.
//
// Nutrition: hunger says how full you are; the diet says what you've been eating. Four food groups (protein, starch,
// fruit and greens, fat) each run down slowly. Keep them all up and you're well fed (you heal and recover faster);
// let one run low and it costs you (weak blows, no energy, no healing, the cold bites), and an empty one hurts.
// Eating the same food again and again fills you less each time (food fatigue), until you eat something else for a
// while. Together they stop any one food being enough.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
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
  float dietMinutes;      // real minutes for a food group to run from full to empty, at rest
  float sameFood;         // how much less each meal of the same food fills you (0.2: 100%, 80%, 60%, ...)
  float dietDamage;       // health per real minute for each empty food group
};
const DifficultyRules& difficultyRules(Difficulty d);

// ---- Nutrition ----
enum class Nutrient : std::uint8_t { Protein, Starch, Produce, Fat };
inline constexpr int kNutrients = 4;
const char* nutrientId(Nutrient n);    // "protein", "starch", "produce", "fat" (the keys in items.json)
const char* nutrientName(Nutrient n);  // "Protein", "Starch", "Fruit & greens", "Fat"
const char* nutrientShort(Nutrient n); // "Protein", "Starch", "Greens", "Fat"
bool nutrientFromId(const std::string& id, Nutrient& out);
using NutrientSet = std::array<float, kNutrients>;

inline constexpr float kDietLow = 25;   // below this a food group starts to cost you
inline constexpr float kDietGood = 50;  // all at or above this: well fed

struct Needs {
  float health = 100, hunger = 100, thirst = 100, stamina = 100;
  float warmth = 100;     // 100 = comfortable; 0 = freezing
  NutrientSet diet{70, 70, 70, 70};  // 0..100 per food group
  bool alive() const { return health > 0; }
  float& operator[](Nutrient n) { return diet[std::size_t(n)]; }
  float operator[](Nutrient n) const { return diet[std::size_t(n)]; }
};

// What the diet is doing to you right now.
struct DietState {
  bool wellFed = false;            // every group at kDietGood or more
  std::array<bool, kNutrients> low{}, empty{};
  float strike = 1, work = 1;      // multiply blow damage and work speed (protein)
  float stamina = 1;               // multiplies stamina recovery (starch; well fed)
  float regen = 1;                 // multiplies health recovery (0 when fruit and greens are low)
  float cold = 1;                  // multiplies how fast you chill (fat)
  float hunger = 1;                // multiplies how fast hunger drains (well fed)
  int lowCount() const;
};
DietState dietState(const Needs& n);
// What each low group does, for the interface ("Weak: your blows and work are slower").
const char* dietLowEffect(Nutrient n);
const char* dietLowTag(Nutrient n);    // a short status: "Weak", "Low energy", "Run down", "Feeling the cold"

// Food fatigue: how many recent meals of each food (by item id); it fades with time.
using FoodFatigue = std::map<std::string, float>;
// How much a food fills you now (1 = fully, down to 0.25), from how tired of it you are.
float varietyFactor(float fatigue, Difficulty d);
// How much one meal adds to the fatigue: small snacks count for less than big meals.
float mealWeight(float hunger);
void fadeFatigue(FoodFatigue& f, Difficulty d, float dtSeconds);
// Notes a meal of `foodId`. Fatigue stops growing a meal past the point where the food fills you least, so even a
// food you've binged on comes back within the hour.
void addMeal(FoodFatigue& f, const std::string& foodId, float hunger, Difficulty d);

// What the player is exposed to and doing this frame.
struct Exposure {
  float airC = 15;        // air temperature where the player stands
  float fireC = 0;        // extra warmth from lit fires nearby
  bool sprinting = false;
  bool working = false;   // harvesting, digging, crafting by hand
  bool swimming = false;
  float clothingC = 0;    // what you wear keeps you this much warmer
  float load = 0;         // weight worn: you tire sooner and get your breath back slower
  bool blocking = false;  // holding a shield up: stamina comes back slowly
  bool sick = false;      // food poisoning: hunger and thirst drain twice as fast, stamina comes back at half speed
  float tipsy = 0;        // drink: 0..100; feels warmer (kTipsyWarmC at 100), works slower
};
inline constexpr float kTipsyWarmC = 4;      // how much warmer you feel at tipsy 100
inline constexpr float kTipsyWork = 0.3f;    // how much slower you work at tipsy 100
inline constexpr float kTipsyLow = 20;       // tipsy from here ...
inline constexpr float kDrunk = 60;          // ... drunk from here
inline constexpr float kTipsyFadeSeconds = 480;  // 100 tipsy fades in this long
// How much slower work goes for this much tipsiness (1 = normal).
inline float tipsyWork(float tipsy) { return 1.0f - kTipsyWork * std::clamp(tipsy, 0.0f, 100.0f) / 100.0f; }

// Felt temperature: air plus nearby fires and what you wear, less a chill while wet.
float feltTemperature(const Exposure& e);
void updateNeeds(Needs& n, Difficulty d, const Exposure& e, float dtSeconds);

}  // namespace pb::survival
