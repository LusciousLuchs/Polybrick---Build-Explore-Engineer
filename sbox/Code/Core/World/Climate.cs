// src/world/Climate.hpp/.cpp. The climate through the year: how much warmer summer is than winter in each biome, and
// where snow lies. Pure arithmetic on a column and the fraction of the year (0 at the spring equinox, 0.25 at the
// longest day; see survival/Sky), so the terrain mesher, the rules and the client agree without sharing any state.
namespace PolyBrick;

public static partial class world {
	// Half the difference between the warmest and the coldest day's mean, in degrees C.
	public static float seasonalSwing(Biome b) {
		switch (b) {
			case Biome.Ocean: return 4;
			case Biome.TropicalCoast: return 2;
			case Biome.Grasslands: return 11;
			case Biome.TemperateForest: return 11;
			case Biome.Desert: return 8;
			case Biome.Jungle: return 2;
			case Biome.Savannah: return 3;
			case Biome.Taiga: return 16;
			case Biome.Tundra: return 14;
			case Biome.Arctic: return 12;
			case Biome.Mountains: return 10;
			case Biome.Swamp: return 8;
			case Biome.Badlands: return 8;
			case Biome.Volcanic: return 5;
			default: return 8;
		}
	}

	// Places with hardly any seasons (jungle, tropical coast): everything grows and fruits all year. (The savannah's
	// seasons are wet and dry rather than warm and cold: its grass browns in the dry autumn and winter.)
	public static bool tropical(Biome b) => seasonalSwing(b) <= 2;

	// -1 on the coldest day .. 1 on the warmest. The warmest day comes a quarter of a season after the longest day, and
	// the coldest a quarter of a season after the shortest.
	public static float seasonCurve(double yearFraction) => (float)cos(2 * ClimateL.kPi * (yearFraction - ClimateL.kWarmest));

	// The column's yearly average shifted by the season (no day-night swing).
	public static float seasonalOffset(Biome b, double yearFraction) => seasonalSwing(b) * seasonCurve(yearFraction);

	public static float dailyMeanTemperature(Column c, double yearFraction) =>
		c.temperature + seasonalOffset(c.biome, yearFraction) - 1.0f;

	// The chance that snow lies on a column on a given day: 1 at a daily mean of -2 C or colder, none at +1 C or warmer
	// (water and the sea floor never). snowy() rolls it per column, so a thaw leaves patches.
	public static float snowChance(Column c, double yearFraction) {
		if (yearFraction < 0 || c.height <= 0 || c.biome == Biome.Ocean) return 0;
		float mean = dailyMeanTemperature(c, yearFraction);
		return clamp((1.0f - mean) / 3.0f, 0.0f, 1.0f);
	}

	public static bool snowy(long x, long z, Column c, double yearFraction) {
		float p = snowChance(c, yearFraction);
		if (p <= 0) return false;
		if (p >= 1) return true;
		// Patches a few cells across, not single cells: the roll follows a coarse grid.
		return noise.unit(noise.hash(ClimateL.kSnowSalt, 0, x >> 2, z >> 2)) < p;
	}

	// Frozen water: on a day whose mean is at or below freezeBelow(), the top cell of open water (y = kIceY, just under
	// sea level) is ice, thick enough to walk on. Ponds and lakes freeze at -2 C, the salty sea only at -6 C. The rest
	// of the water stays liquid under it. -1 for the year fraction: no ice (creative).
	public const int kIceY = -1;
	public static float freezeBelow(Column c) => c.biome == Biome.Ocean ? -6.0f : -2.0f;
	public static bool frozenOver(Column c, double yearFraction) {
		if (yearFraction < 0 || c.height > kIceY) return false;  // no open water at y = -1
		return dailyMeanTemperature(c, yearFraction) <= freezeBelow(c);
	}

	// How a plant's leaves look on a day with this mean temperature in this season (0 spring .. 3 winter): deciduous
	// leaves bud in a cool spring, turn and fall as autumn cools, and are gone through a cold winter; grass and bushes
	// wither brown in the cold, or in the savannah's dry season. In the tropics everything stays green.
	public static LeafStage leafStage(Foliage f, Biome b, float mean, int season) {
		if (f == Foliage.Evergreen || tropical(b)) return LeafStage.Green;
		if (f == Foliage.Withers) {
			if (b == Biome.Savannah) return season == 3 ? LeafStage.Bare : season == 2 ? LeafStage.Turning : LeafStage.Green;
			if (mean < 2) return LeafStage.Bare;
			if (mean < 6 && season >= 2) return LeafStage.Turning;
			return LeafStage.Green;
		}
		switch (season) {
			case 0:  // spring: out once it's mild
				return mean < 4 ? LeafStage.Bare : mean < 9 ? LeafStage.Budding : LeafStage.Green;
			case 1: return mean < 3 ? LeafStage.Bare : LeafStage.Green;
			case 2:  // autumn: turning as it cools, then falling
				return mean >= 14 ? LeafStage.Green : mean >= 9 ? LeafStage.Turning : mean >= 4 ? LeafStage.Autumn : LeafStage.Bare;
			default:  // winter: bare unless it's mild
				return mean >= 10 ? LeafStage.Green : mean >= 6 ? LeafStage.Autumn : LeafStage.Bare;
		}
	}

	static class ClimateL {
		public const double kPi = 3.14159265358979323846;
		public const double kWarmest = 0.3125;  // a quarter of a season after the longest day (0.25)
		public const ulong kSnowSalt = 0x5e0fa11ul;
	}
}
