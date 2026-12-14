// Food spoilage (docs/FARMING_PLAN.md section 2). Every stack of perishable food has a freshness from 1 (fresh) to 0
// (rotten). An item's shelf life is how many game days it lasts at 20 C; every 10 C warmer doubles how fast it goes
// off and every 10 C cooler halves it, and frozen food (below 0 C) keeps twenty times longer than at 0 C. Rotten food
// turns into rot. Pure functions: the world decides where food is and how warm it is there.
#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "survival/Inventory.hpp"
#include "survival/Needs.hpp"

namespace pb::survival {

// The new-world setting: how fast food spoils (Off for players who don't want to think about it).
enum class Spoilage : std::uint8_t { Off, Slow, Normal, Fast };
const char* spoilageName(Spoilage s);   // "Off", "Slow", "Normal", "Fast"
const char* spoilageId(Spoilage s);     // "off", "slow", "normal", "fast"
bool spoilageFromId(const std::string& id, Spoilage& out);
float spoilageScale(Spoilage s);        // 0, 0.5, 1, 1.5
Spoilage defaultSpoilage(Difficulty d); // Slow on Relaxed, Normal otherwise

enum class FreshStage : std::uint8_t { Fresh, Stale, Spoiled, Rotten };
inline constexpr float kStaleBelow = 0.5f, kSpoiledBelow = 0.2f;
FreshStage freshStage(float fresh);
const char* freshStageName(FreshStage s);  // "Fresh", "Stale", "Spoiled", "Rotten"
// How much of its value food gives you at a stage: 1, 0.7, 0.4, 0.
float freshValue(FreshStage s);
// Chance that eating spoiled food gives you food poisoning (halved for cooked food).
inline constexpr float kPoisonChance = 0.5f;
// Food poisoning lasts this long (real seconds); you lose some of what you've eaten about this often.
inline constexpr float kSickMinSeconds = 180, kSickMaxSeconds = 360, kSickRetchSeconds = 45;

// How fast food spoils at a temperature, relative to 20 C.
float spoilRate(float tempC);

// An icebox with ice in it keeps food this cold, however warm it is outside.
inline constexpr float kIceboxC = 2;

// Where food is kept, for how fast it spoils there.
struct Keeping {
  float tempC = 20;       // the temperature around it
  float scale = 1;        // the world's Spoilage setting (spoilageScale)
  float dryKeep = 1;      // a sealed jar: dry foods last this many times longer
  float insulation = 0;   // an icebox: its ice melts this many times slower (0: not one)
  bool iced = false;      // an icebox with ice in it: food keeps at kIceboxC
  float foodC() const;    // the temperature food is kept at
};

// Freshness a stack of `item` loses over `days` game days.
float freshLoss(const ItemDef& item, const Keeping& k, double days);
// Game days until freshness falls from `fresh` to `to` (0: rotten); infinite if it doesn't spoil there.
double daysUntil(const ItemDef& item, float fresh, float to, const Keeping& k);

// Melting: what a piece of ice or snow loses over `days` when `pieces` of it are kept together. A heap melts from its
// surface, so n pieces together last n^(1/3) times as long as one alone; above freezing, the rate grows with how
// warm it is, slowed by an icebox's insulation.
float meltLoss(const ItemDef& item, const Keeping& k, double days, int pieces);
// How many pieces of melting things (ice, snow) the stacks hold.
int meltingPieces(std::span<const ItemStack> stacks, const Rules& rules);

// Ages stacks by `days` game days. Rotten stacks turn into rot (the item's rotsTo), count for count; melted ones are
// gone. An icebox (k.insulation > 0) keeps its food cold while it holds ice (k.iced is worked out here). Returns how
// many stacks of food rotted; `melted`, if given, counts the stacks that melted away.
int spoilStacks(std::span<ItemStack> stacks, const Rules& rules, Keeping k, double days, int* melted = nullptr);

// How to say a stack's freshness where it's kept: "Fresh: stale in 3 days here", or for ice, "Melting: gone in 2 days
// here" (with `pieces` of it kept together).
std::string freshLabel(const ItemDef& item, float fresh, const Keeping& k, int pieces = 1);

}  // namespace pb::survival
