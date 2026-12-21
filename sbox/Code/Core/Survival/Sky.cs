// Where the sun, the moon and the stars are, and how full the moon is, at a given world time. Pure arithmetic, so the
// game draws it and the rules (night monsters, moonlight) agree.
//
// Local axes are the world's: +x east, +y up, -z north. The world sits at kLatitude north. The sun goes round the
// ecliptic once a year, tilted kSunTiltDeg to the equator, so summer days are long and winter nights are long; the
// moon goes round its phases every kMoonDays days. Stars are given in equatorial axes, as art/sky/build_sky.py writes
// them: +y the north celestial pole, a star at right ascension RA and declination DEC at
// (cos DEC cos RA, sin DEC, -cos DEC sin RA). Over a year the night sky turns once, so different constellations are
// up in different seasons.
//
// The calendar: a year is four seasons of the world's Season length (6, 12 or 24 days, 12 by default). The world
// begins on day 1 of spring, the spring equinox; the longest day is day 1 of summer.
// Port of src/survival/Sky.hpp/.cpp.
namespace PolyBrick;

public static partial class survival {
	public enum Season : byte { Spring, Summer, Autumn, Winter }

	public struct Calendar {
		public int day = 1;               // days since the world began, from 1
		public int year = 1;              // from 1
		public Season season = Season.Spring;
		public int dayOfSeason = 1;       // 1..seasonDays
		public int seasonDays = 12;
		public double yearFraction = 0;   // 0 at the spring equinox, 0.25 at midsummer, ...
		public double dayFraction = 0;    // the same at the middle of today: steady all day, for what changes daily (snow)
		public Calendar() {}
	}

	public struct SkyState {
		public DVec3 sun, moon;       // unit directions to them
		public float moonPhase = 0;   // 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter
		public float moonLit = 0;     // share of the moon's face that is lit, 0..1
		public int day = 0;           // days since the world began
		// Equatorial to local: local = ex * x + ey * y + ez * z.
		public DVec3 ex, ey, ez;
		public SkyState() {}
		public readonly DVec3 toLocal(DVec3 eq) =>
			new DVec3(ex.x * eq.x + ey.x * eq.y + ez.x * eq.z, ex.y * eq.x + ey.y * eq.y + ez.y * eq.z,
			          ex.z * eq.x + ey.z * eq.y + ez.z * eq.z);
	}

	public const double kLatitudeDeg = 40;
	public const double kSunTiltDeg = 23.4;
	public const double kMoonDays = 8;
	public const int kDefaultSeasonDays = 12;
	public const double kYearDays = 4 * kDefaultSeasonDays;

	// Season lengths the world settings offer, and the range a saved world is held to.
	public static readonly int[] kSeasonLengths = { 6, 12, 24 };
	public static int clampSeasonDays(int days) => days < 3 ? 3 : days > 96 ? 96 : days;

	// The sun's declination (radians) a fraction of the way through the year.
	public static double sunDeclination(double yearFraction) => SkyL.eclipticDec(2 * SkyL.kPi * yearFraction);
	// Sine of the sun's height at noon, and the hours of daylight (sun above the horizon) out of 24, on a given day.
	public static double noonSunHeight(double yearFraction) =>
		G.sin(SkyL.kPi / 2 - kLatitudeDeg * SkyL.kRad + sunDeclination(yearFraction));
	public static double daylightHours(double yearFraction) {
		double c = -G.tan(kLatitudeDeg * SkyL.kRad) * G.tan(sunDeclination(yearFraction));
		if (c <= -1) return 24;
		if (c >= 1) return 0;
		return 24 * G.acos(c) / SkyL.kPi;
	}

	// time: seconds since the world began; daySeconds: the world's day length; seasonDays: the world's season length.
	public static Calendar calendarAt(double time, double daySeconds, int seasonDays = kDefaultSeasonDays) {
		var c = new Calendar();
		c.seasonDays = clampSeasonDays(seasonDays);
		int yearDays = 4 * c.seasonDays;
		double days = daySeconds > 0 ? G.max(0.0, time / daySeconds) : 0;
		long d = (long)G.floor(days);
		c.day = (int)(d + 1);
		c.year = (int)(d / yearDays) + 1;
		int dayOfYear = (int)(d % yearDays);
		c.season = (Season)(dayOfYear / c.seasonDays);
		c.dayOfSeason = dayOfYear % c.seasonDays + 1;
		c.yearFraction = G.fmod(days, (double)yearDays) / yearDays;
		c.dayFraction = (dayOfYear + 0.5) / yearDays;
		return c;
	}

	public static string seasonName(Season s) {
		switch (s) {
			case Season.Spring: return "Spring";
			case Season.Summer: return "Summer";
			case Season.Autumn: return "Autumn";
			default: return "Winter";
		}
	}

	public static SkyState skyAt(double time, double daySeconds, int seasonDays = kDefaultSeasonDays) {
		var s = new SkyState();
		double days = daySeconds > 0 ? time / daySeconds : 0;
		s.day = (int)G.floor(days);
		double tod = days - G.floor(days);
		double yearDays = 4.0 * clampSeasonDays(seasonDays);
		// The sun crosses the meridian at noon; it creeps round the ecliptic once a year, north of the equator in spring
		// and summer and south of it in autumn and winter.
		double hourSun = (tod - 0.5) * 2 * SkyL.kPi;
		double raSun = 2 * SkyL.kPi * (days / yearDays);
		double lst = hourSun + raSun;  // local sidereal angle: the right ascension on the meridian
		double phi = kLatitudeDeg * SkyL.kPi / 180;
		DVec3 E = new DVec3(1, 0, 0), P = new DVec3(0, G.sin(phi), -G.cos(phi)), Q = new DVec3(0, G.cos(phi), G.sin(phi));
		double c = G.cos(lst), sn = G.sin(lst);
		s.ex = new DVec3(c * Q.x - sn * E.x, c * Q.y - sn * E.y, c * Q.z - sn * E.z);
		s.ey = P;
		s.ez = new DVec3(-(sn * Q.x + c * E.x), -(sn * Q.y + c * E.y), -(sn * Q.z + c * E.z));
		SkyState st = s;
		DVec3 at(double ra, double dec) => st.toLocal(new DVec3(G.cos(dec) * G.cos(ra), G.sin(dec), -G.cos(dec) * G.sin(ra)));
		s.sun = at(raSun, SkyL.eclipticDec(raSun));
		// The moon starts full and runs ahead of the sun round the ecliptic, a whole turn every cycle (so a winter full moon,
		// opposite the low sun, rides high); it wanders a little north and south of the ecliptic.
		double phase = G.fmod(days / kMoonDays + 0.5, 1.0);
		s.moonPhase = (float)phase;
		s.moonLit = (float)(0.5 * (1 - G.cos(2 * SkyL.kPi * phase)));
		double raMoon = raSun + 2 * SkyL.kPi * phase;
		s.moon = at(raMoon, SkyL.eclipticDec(raMoon) + 5.0 * SkyL.kRad * G.sin(2 * SkyL.kPi * days / 27.3));
		return s;
	}

	// "New moon", "Waxing crescent", "First quarter", ... "Full moon", ... "Waning crescent".
	public static string moonPhaseName(float p) {
		int i = (int)G.floor((double)p * 8 + 0.5) % 8;
		if (i < 0) i += 8;
		return SkyL.kMoonNames[i];
	}
}

file static class SkyL {
	public const double kPi = 3.14159265358979323846;
	public const double kRad = kPi / 180;
	// How far along the ecliptic something is, to its declination.
	public static double eclipticDec(double longitude) => G.asin(G.sin(survival.kSunTiltDeg * kRad) * G.sin(longitude));
	public static readonly string[] kMoonNames = { "New moon", "Waxing crescent", "First quarter", "Waxing gibbous",
	                                               "Full moon", "Waning gibbous", "Last quarter", "Waning crescent" };
}
