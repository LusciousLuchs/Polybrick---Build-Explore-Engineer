// Where the sun, the moon and the stars are, and how full the moon is, at a given world time. Pure arithmetic, so the
// game draws it and the rules (night monsters, moonlight) agree.
//
// Local axes are the world's: +x east, +y up, -z north. The world sits at kLatitude north, the sun stays on the
// celestial equator (days and nights are always even), and the moon goes round its phases every kMoonDays days.
// Stars are given in equatorial axes, as art/sky/build_sky.py writes them: +y the north celestial pole, a star at
// right ascension RA and declination DEC at (cos DEC cos RA, sin DEC, -cos DEC sin RA). Over a "year" of kYearDays
// days the night sky turns once, so different constellations are up on different nights.
#pragma once

#include "core/Lattice.hpp"

namespace pb::survival {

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
inline constexpr double kMoonDays = 8;
inline constexpr double kYearDays = 48;

// time: seconds since the world began; daySeconds: the world's day length.
SkyState skyAt(double time, double daySeconds);
// "New moon", "Waxing crescent", "First quarter", ... "Full moon", ... "Waning crescent".
const char* moonPhaseName(float phase);

}  // namespace pb::survival
