// The climate through the year: how much warmer summer is than winter in each biome, and where snow lies. Pure
// arithmetic on a column and the fraction of the year (0 at the spring equinox, 0.25 at the longest day; see
// survival/Sky.hpp), so the terrain mesher, the rules and the client agree without sharing any state.
#pragma once

#include <cstdint>

#include "world/WorldGen.hpp"

namespace pb::world {

// Half the difference between the warmest and the coldest day's mean, in degrees C.
float seasonalSwing(Biome b);
// -1 on the coldest day .. 1 on the warmest. The warmest day comes a quarter of a season after the longest day, and
// the coldest a quarter of a season after the shortest.
float seasonCurve(double yearFraction);
// The column's yearly average shifted by the season (no day-night swing).
float seasonalOffset(Biome b, double yearFraction);
float dailyMeanTemperature(const Column& c, double yearFraction);
// Places with hardly any seasons (jungle, tropical coast): everything grows and fruits all year. (The savannah's
// seasons are wet and dry rather than warm and cold: its grass browns in the dry autumn and winter.)
bool tropical(Biome b);
// The chance that snow lies on a column on a given day: 1 at a daily mean of -2 C or colder, none at +1 C or warmer
// (water and the sea floor never). snowy() rolls it per column, so a thaw leaves patches.
float snowChance(const Column& c, double yearFraction);
bool snowy(std::int64_t x, std::int64_t z, const Column& c, double yearFraction);

// Frozen water: on a day whose mean is at or below freezeBelow(), the top cell of open water (y = kIceY, just under
// sea level) is ice, thick enough to walk on. Ponds and lakes freeze at -2 C, the salty sea only at -6 C. The rest of
// the water stays liquid under it. -1 for the year fraction: no ice (creative).
inline constexpr std::int32_t kIceY = -1;
float freezeBelow(const Column& c);
bool frozenOver(const Column& c, double yearFraction);

// How a plant's leaves look on a day with this mean temperature in this season (0 spring .. 3 winter): deciduous
// leaves bud in a cool spring, turn and fall as autumn cools, and are gone through a cold winter; grass and bushes
// wither brown in the cold, or in the savannah's dry season. In the tropics everything stays green.
LeafStage leafStage(Foliage f, Biome b, float dailyMean, int season);

}  // namespace pb::world
