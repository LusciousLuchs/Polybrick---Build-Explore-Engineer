#include "survival/Needs.hpp"

#include <algorithm>

namespace pb::survival {

namespace {
const DifficultyRules kRules[3] = {
    // hunger thirst starve cold  regen wear keep  coldRate creatureDamage creatureHealth enemySpawns
    {150, 100, 2.0f, 1.5f, 6.0f, 0.5f, true, 0.8f, 0.5f, 1.0f, 1.0f},    // Relaxed: needs are a gentle nudge; animals bite softly
    {80, 55, 5.0f, 4.0f, 3.0f, 1.0f, true, 1.5f, 1.0f, 1.0f, 1.0f},      // Normal
    // Demanding: lose your pack on death; animals take half again as many blows, and twice the enemies roam.
    {45, 30, 10.0f, 8.0f, 1.5f, 1.5f, false, 2.5f, 1.0f, 1.5f, 2.0f},
};
const char* kNames[3] = {"Relaxed", "Normal", "Demanding"};
const char* kIds[3] = {"relaxed", "normal", "demanding"};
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

float feltTemperature(const Exposure& e) { return e.airC + e.fireC - (e.swimming ? 8.0f : 0.0f); }

void updateNeeds(Needs& n, Difficulty d, const Exposure& e, float dt) {
  if (!n.alive() || dt <= 0) return;
  const DifficultyRules& r = difficultyRules(d);
  const float minutes = dt / 60.0f;
  const float felt = feltTemperature(e);

  // Hunger and thirst: effort burns more; heat makes you thirsty.
  float effort = 1.0f + (e.sprinting ? 1.0f : 0.0f) + (e.working ? 0.5f : 0.0f) + (e.swimming ? 0.8f : 0.0f);
  float heat = felt > kHotC ? 1.0f + (felt - kHotC) * 0.08f : 1.0f;
  n.hunger = std::max(0.0f, n.hunger - 100.0f / r.hungerMinutes * effort * minutes);
  n.thirst = std::max(0.0f, n.thirst - 100.0f / r.thirstMinutes * effort * heat * minutes);

  // Stamina: sprinting and swimming spend it; resting gets it back, slower when hungry, thirsty or cold.
  if (e.sprinting) n.stamina -= 12.0f * dt;
  else if (e.swimming) n.stamina -= 3.0f * dt;
  else {
    float regen = 18.0f;
    if (n.hunger < 15 || n.thirst < 15) regen *= 0.4f;
    if (n.warmth < 30) regen *= 0.5f;
    n.stamina += regen * dt * (e.working ? 0.5f : 1.0f);
  }
  n.stamina = std::clamp(n.stamina, 0.0f, 100.0f);

  // Warmth: falls in proportion to how cold it is; recovers when comfortable (fast by a fire).
  if (felt < kComfortC) n.warmth -= (kComfortC - felt) * r.coldRate * minutes;
  else n.warmth += (10.0f + (felt - kComfortC) * 1.5f) * minutes * (e.fireC > 0 ? 3.0f : 1.0f);
  n.warmth = std::clamp(n.warmth, 0.0f, 100.0f);

  // Health.
  float dmg = 0;
  if (n.hunger <= 0) dmg += r.starveDamage;
  if (n.thirst <= 0) dmg += r.starveDamage * 1.5f;
  if (n.warmth <= 0) dmg += r.coldDamage;
  if (dmg > 0) n.health -= dmg * minutes;
  else if (n.hunger > 40 && n.thirst > 40 && n.warmth > 40) n.health += r.regenPerMinute * minutes;
  n.health = std::clamp(n.health, 0.0f, 100.0f);
}

}  // namespace pb::survival
