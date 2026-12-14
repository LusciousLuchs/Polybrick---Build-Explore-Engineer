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
#pragma once

#include <cstdint>

#include "core/Lattice.hpp"

namespace pb::survival {

enum class Season : std::uint8_t { Spring, Summer, Autumn, Winter };

struct Calendar {
  int day = 1;               // days since the world began, from 1
  int year = 1;              // from 1
  Season season = Season::Spring;
  int dayOfSeason = 1;       // 1..seasonDays
  int seasonDays = 12;
  double yearFraction = 0;   // 0 at the spring equinox, 0.25 at midsummer, ...
  double dayFraction = 0;    // the same at the middle of today: steady all day, for what changes daily (snow)
};

struct SkyState {
  DVec3 sun, moon;       // unit directions to them
  float moonPhase = 0;   // 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter
  float moonLit = 0;     // share of the moon's face that is lit, 0..1
  int day = 0;           // days since the world began
  // Equatorial to local: local = ex * x + ey * y + ez * z.
  DVec3 ex, ey, ez;
  DVec3 toLocal(DVec3 eq) const {
    return {ex.x * eq.x + ey.x * eq.y + ez.x * eq.z, ex.y * eq.x + ey.y * eq.y + ez.y * eq.z,
            ex.z * eq.x + ey.z * eq.y + ez.z * eq.z};
  }
};

inline constexpr double kLatitudeDeg = 40;
inline constexpr double kSunTiltDeg = 23.4;
inline constexpr double kMoonDays = 8;
inline constexpr int kDefaultSeasonDays = 12;
inline constexpr double kYearDays = 4 * kDefaultSeasonDays;

// Season lengths the world settings offer, and the range a saved world is held to.
inline constexpr int kSeasonLengths[3] = {6, 12, 24};
int clampSeasonDays(int days);

// time: seconds since the world began; daySeconds: the world's day length; seasonDays: the world's season length.
SkyState skyAt(double time, double daySeconds, int seasonDays = kDefaultSeasonDays);
Calendar calendarAt(double time, double daySeconds, int seasonDays = kDefaultSeasonDays);
const char* seasonName(Season s);
// The sun's declination (radians) a fraction of the way through the year.
double sunDeclination(double yearFraction);
// Sine of the sun's height at noon, and the hours of daylight (sun above the horizon) out of 24, on a given day.
double noonSunHeight(double yearFraction);
double daylightHours(double yearFraction);
// "New moon", "Waxing crescent", "First quarter", ... "Full moon", ... "Waning crescent".
const char* moonPhaseName(float phase);

}  // namespace pb::survival
