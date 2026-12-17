#include "survival/Needs.hpp"

#include <algorithm>

namespace pb::survival {

namespace {
const DifficultyRules kRules[3] = {
    // hunger thirst starve cold  regen wear keep  coldRate creatureDamage creatureHealth enemySpawns
    //   dietMinutes sameFood dietDamage
    // Relaxed: needs are a gentle nudge; animals bite softly; an empty food group only slows you.
    {150, 100, 2.0f, 1.5f, 6.0f, 0.5f, true, 0.8f, 0.5f, 1.0f, 1.0f, 300, 0.12f, 0.0f},
    {80, 55, 5.0f, 4.0f, 3.0f, 1.0f, true, 1.5f, 1.0f, 1.0f, 1.0f, 160, 0.2f, 1.0f},  // Normal
    // Demanding: lose your pack on death; animals take half again as many blows, and twice the enemies roam.
    {45, 30, 10.0f, 8.0f, 1.5f, 1.5f, false, 2.5f, 1.0f, 1.5f, 2.0f, 100, 0.25f, 2.0f},
};
const char* kNames[3] = {"Relaxed", "Normal", "Demanding"};
const char* kIds[3] = {"relaxed", "normal", "demanding"};
const char* kNutrientIds[kNutrients] = {"protein", "starch", "produce", "fat"};
const char* kNutrientNames[kNutrients] = {"Protein", "Starch", "Fruit & greens", "Fat"};
const char* kNutrientShort[kNutrients] = {"Protein", "Starch", "Greens", "Fat"};
const char* kLowTags[kNutrients] = {"Weak", "Low energy", "Run down", "Feeling the cold"};
const char* kLowEffects[kNutrients] = {
    "Weak: your blows land softer and work goes slower. Eat meat, nuts or mushrooms.",
    "Low energy: stamina comes back slowly. Eat bread, roots or grain.",
    "Run down: you don't heal. Eat berries, greens, cactus or coconut.",
    "Feeling the cold: you chill faster. Eat nuts, coconut or cooked meat.",
};
constexpr float kFatigueMinutes = 12;  // real minutes for one meal's worth of fatigue to fade (Normal)
constexpr float kComfortC = 12;   // felt temperature at or above which you warm back up
constexpr float kHotC = 32;       // above this you sweat: thirst drains faster
}  // namespace

const char* difficultyName(Difficulty d) { return kNames[int(d)]; }
const char* difficultyId(Difficulty d) { return kIds[int(d)]; }
bool difficultyFromId(const std::string& id, Difficulty& out) {
  for (int i = 0; i < 3; ++i)
    if (id == kIds[i]) {
      out = Difficulty(i);
      return true;
    }
  return false;
}
const DifficultyRules& difficultyRules(Difficulty d) { return kRules[int(d)]; }

const char* nutrientId(Nutrient n) { return kNutrientIds[int(n)]; }
const char* nutrientName(Nutrient n) { return kNutrientNames[int(n)]; }
const char* nutrientShort(Nutrient n) { return kNutrientShort[int(n)]; }
bool nutrientFromId(const std::string& id, Nutrient& out) {
  for (int i = 0; i < kNutrients; ++i)
    if (id == kNutrientIds[i]) {
      out = Nutrient(i);
      return true;
    }
  return false;
}
const char* dietLowEffect(Nutrient n) { return kLowEffects[int(n)]; }
const char* dietLowTag(Nutrient n) { return kLowTags[int(n)]; }

int DietState::lowCount() const {
  int c = 0;
  for (bool b : low) c += b ? 1 : 0;
  return c;
}

DietState dietState(const Needs& n) {
  DietState s;
  s.wellFed = true;
  for (int i = 0; i < kNutrients; ++i) {
    s.low[std::size_t(i)] = n.diet[std::size_t(i)] < kDietLow;
    s.empty[std::size_t(i)] = n.diet[std::size_t(i)] <= 0;
    if (n.diet[std::size_t(i)] < kDietGood) s.wellFed = false;
  }
  if (s.wellFed) {
    s.regen = 1.5f;
    s.stamina = 1.2f;
    s.hunger = 0.85f;
  }
  if (s.low[size_t(Nutrient::Protein)]) {
    s.strike = 0.75f;
    s.work = 0.8f;
  }
  if (s.low[size_t(Nutrient::Starch)]) s.stamina = 0.6f;
  if (s.low[size_t(Nutrient::Produce)]) s.regen = 0;
  if (s.low[size_t(Nutrient::Fat)]) s.cold = 1.4f;
  return s;
}

float varietyFactor(float fatigue, Difficulty d) {
  return std::clamp(1.0f - difficultyRules(d).sameFood * std::max(0.0f, fatigue), 0.25f, 1.0f);
}

float mealWeight(float hunger) { return std::clamp(hunger / 20.0f, 0.3f, 1.5f); }

void fadeFatigue(FoodFatigue& f, Difficulty d, float dt) {
  // Harder settings remember what you ate for longer.
  const float minutes = kFatigueMinutes * (d == Difficulty::Relaxed ? 0.7f : d == Difficulty::Demanding ? 1.4f : 1.0f);
  const float fade = dt / 60.0f / minutes;
  for (auto it = f.begin(); it != f.end();) {
    it->second -= fade;
    it = it->second <= 0 ? f.erase(it) : std::next(it);
  }
}

void addMeal(FoodFatigue& f, const std::string& foodId, float hunger, Difficulty d) {
  const float cap = 0.75f / difficultyRules(d).sameFood + 1.0f;
  float& v = f[foodId];
  v = std::min(cap, v + mealWeight(hunger));
}

float feltTemperature(const Exposure& e) {
  // Wet clothes keep little warmth.
  return e.airC + e.fireC + e.clothingC * (e.swimming ? 0.3f : 1.0f) - (e.swimming ? 8.0f : 0.0f) +
         kTipsyWarmC * std::clamp(e.tipsy, 0.0f, 100.0f) / 100.0f;
}

void updateNeeds(Needs& n, Difficulty d, const Exposure& e, float dt) {
  if (!n.alive() || dt <= 0) return;
  const DifficultyRules& r = difficultyRules(d);
  const float minutes = dt / 60.0f;
  const float felt = feltTemperature(e);

  const DietState diet = dietState(n);

  // Hunger and thirst: effort burns more; heat makes you thirsty. A good diet keeps you full longer.
  float effort = 1.0f + (e.sprinting ? 1.0f : 0.0f) + (e.working ? 0.5f : 0.0f) + (e.swimming ? 0.8f : 0.0f);
  float heat = felt > kHotC ? 1.0f + (felt - kHotC) * 0.08f : 1.0f;
  const float sick = e.sick ? 2.0f : 1.0f;
  n.hunger = std::max(0.0f, n.hunger - 100.0f / r.hungerMinutes * effort * diet.hunger * sick * minutes);
  n.thirst = std::max(0.0f, n.thirst - 100.0f / r.thirstMinutes * effort * heat * sick * minutes);
  // The food groups run down too, more slowly, and faster when you work hard.
  for (float& g : n.diet) g = std::max(0.0f, g - 100.0f / r.dietMinutes * effort * minutes);

  // Stamina: sprinting and swimming spend it; resting gets it back, slower when hungry, thirsty, cold or short of
  // starch.
  const float burden = 1.0f + e.load * 0.03f;
  if (e.sprinting) n.stamina -= 12.0f * burden * dt;
  else if (e.swimming) n.stamina -= 3.0f * burden * dt;
  else {
    float regen = 18.0f * diet.stamina / (1.0f + e.load * 0.02f);
    if (e.blocking) regen *= 0.1f;  // holding a shield up is work: blocking a big animal wears you down
    if (n.hunger < 15 || n.thirst < 15) regen *= 0.4f;
    if (n.warmth < 30) regen *= 0.5f;
    if (e.sick) regen *= 0.5f;
    n.stamina += regen * dt * (e.working ? 0.5f : 1.0f);
  }
  n.stamina = std::clamp(n.stamina, 0.0f, 100.0f);

  // Warmth: falls in proportion to how cold it is (faster without fat); recovers when comfortable (fast by a fire).
  if (felt < kComfortC) n.warmth -= (kComfortC - felt) * r.coldRate * diet.cold * minutes;
  else n.warmth += (10.0f + (felt - kComfortC) * 1.5f) * minutes * (e.fireC > 0 ? 3.0f : 1.0f);
  n.warmth = std::clamp(n.warmth, 0.0f, 100.0f);

  // Health.
  float dmg = 0;
  if (n.hunger <= 0) dmg += r.starveDamage;
  if (n.thirst <= 0) dmg += r.starveDamage * 1.5f;
  if (n.warmth <= 0) dmg += r.coldDamage;
  for (bool empty : diet.empty) dmg += empty ? r.dietDamage : 0.0f;
  if (dmg > 0) n.health -= dmg * minutes;
  else if (n.hunger > 40 && n.thirst > 40 && n.warmth > 40) n.health += r.regenPerMinute * diet.regen * minutes;
  n.health = std::clamp(n.health, 0.0f, 100.0f);
}

}  // namespace pb::survival
