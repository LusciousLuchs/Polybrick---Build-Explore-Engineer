#include "world/Climate.hpp"

#include <algorithm>
#include <cmath>

#include "world/Noise.hpp"

namespace pb::world {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kWarmest = 0.3125;  // a quarter of a season after the longest day (0.25)
constexpr std::uint64_t kSnowSalt = 0x5e0f'a11ull;
}  // namespace

float seasonalSwing(Biome b) {
  switch (b) {
    case Biome::Ocean: return 4;
    case Biome::TropicalCoast: return 2;
    case Biome::Grasslands: return 11;
    case Biome::TemperateForest: return 11;
    case Biome::Desert: return 8;
    case Biome::Jungle: return 2;
    case Biome::Savannah: return 3;
    case Biome::Taiga: return 16;
    case Biome::Tundra: return 14;
    case Biome::Arctic: return 12;
    case Biome::Mountains: return 10;
    case Biome::Swamp: return 8;
    case Biome::Badlands: return 8;
    case Biome::Volcanic: return 5;
    default: return 8;
  }
}

bool tropical(Biome b) { return seasonalSwing(b) <= 2; }

float seasonCurve(double yearFraction) { return float(std::cos(2 * kPi * (yearFraction - kWarmest))); }

float seasonalOffset(Biome b, double yearFraction) { return seasonalSwing(b) * seasonCurve(yearFraction); }

float dailyMeanTemperature(const Column& c, double yearFraction) {
  return c.temperature + seasonalOffset(c.biome, yearFraction) - 1.0f;
}

float snowChance(const Column& c, double yearFraction) {
  if (yearFraction < 0 || c.height <= 0 || c.biome == Biome::Ocean) return 0;
  const float mean = dailyMeanTemperature(c, yearFraction);
  return std::clamp((1.0f - mean) / 3.0f, 0.0f, 1.0f);
}

bool snowy(std::int64_t x, std::int64_t z, const Column& c, double yearFraction) {
  const float p = snowChance(c, yearFraction);
  if (p <= 0) return false;
  if (p >= 1) return true;
  // Patches a few cells across, not single cells: the roll follows a coarse grid.
  return noise::unit(noise::hash(kSnowSalt, 0, x >> 2, z >> 2)) < p;
}

float freezeBelow(const Column& c) { return c.biome == Biome::Ocean ? -6.0f : -2.0f; }

bool frozenOver(const Column& c, double yearFraction) {
  if (yearFraction < 0 || c.height > kIceY) return false;  // no open water at y = -1
  return dailyMeanTemperature(c, yearFraction) <= freezeBelow(c);
}

LeafStage leafStage(Foliage f, Biome b, float mean, int season) {
  if (f == Foliage::Evergreen || tropical(b)) return LeafStage::Green;
  if (f == Foliage::Withers) {
    if (b == Biome::Savannah) return season == 3 ? LeafStage::Bare : season == 2 ? LeafStage::Turning : LeafStage::Green;
    if (mean < 2) return LeafStage::Bare;
    if (mean < 6 && season >= 2) return LeafStage::Turning;
    return LeafStage::Green;
  }
  switch (season) {
    case 0:  // spring: out once it's mild
      return mean < 4 ? LeafStage::Bare : mean < 9 ? LeafStage::Budding : LeafStage::Green;
    case 1: return mean < 3 ? LeafStage::Bare : LeafStage::Green;
    case 2:  // autumn: turning as it cools, then falling
      return mean >= 14 ? LeafStage::Green : mean >= 9 ? LeafStage::Turning : mean >= 4 ? LeafStage::Autumn : LeafStage::Bare;
    default:  // winter: bare unless it's mild
      return mean >= 10 ? LeafStage::Green : mean >= 6 ? LeafStage::Autumn : LeafStage::Bare;
  }
}

}  // namespace pb::world
