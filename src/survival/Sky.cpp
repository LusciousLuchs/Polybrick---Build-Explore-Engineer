#include "survival/Sky.hpp"

#include <algorithm>
#include <cmath>

namespace pb::survival {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kRad = kPi / 180;

// How far along the ecliptic something is, to its declination.
double eclipticDec(double longitude) { return std::asin(std::sin(kSunTiltDeg * kRad) * std::sin(longitude)); }
}  // namespace

int clampSeasonDays(int days) { return days < 3 ? 3 : days > 96 ? 96 : days; }

double sunDeclination(double yearFraction) { return eclipticDec(2 * kPi * yearFraction); }

double noonSunHeight(double yearFraction) {
  return std::sin(kPi / 2 - kLatitudeDeg * kRad + sunDeclination(yearFraction));
}

double daylightHours(double yearFraction) {
  const double c = -std::tan(kLatitudeDeg * kRad) * std::tan(sunDeclination(yearFraction));
  if (c <= -1) return 24;
  if (c >= 1) return 0;
  return 24 * std::acos(c) / kPi;
}

Calendar calendarAt(double time, double daySeconds, int seasonDays) {
  Calendar c;
  c.seasonDays = clampSeasonDays(seasonDays);
  const int yearDays = 4 * c.seasonDays;
  const double days = daySeconds > 0 ? std::max(0.0, time / daySeconds) : 0;
  const long long d = (long long)std::floor(days);
  c.day = int(d + 1);
  c.year = int(d / yearDays) + 1;
  const int dayOfYear = int(d % yearDays);
  c.season = Season(dayOfYear / c.seasonDays);
  c.dayOfSeason = dayOfYear % c.seasonDays + 1;
  c.yearFraction = std::fmod(days, double(yearDays)) / yearDays;
  c.dayFraction = (dayOfYear + 0.5) / yearDays;
  return c;
}

const char* seasonName(Season s) {
  switch (s) {
    case Season::Spring: return "Spring";
    case Season::Summer: return "Summer";
    case Season::Autumn: return "Autumn";
    default: return "Winter";
  }
}

SkyState skyAt(double time, double daySeconds, int seasonDays) {
  SkyState s;
  const double days = daySeconds > 0 ? time / daySeconds : 0;
  s.day = int(std::floor(days));
  const double tod = days - std::floor(days);
  const double yearDays = 4.0 * clampSeasonDays(seasonDays);
  // The sun crosses the meridian at noon; it creeps round the ecliptic once a year, north of the equator in spring
  // and summer and south of it in autumn and winter.
  const double hourSun = (tod - 0.5) * 2 * kPi;
  const double raSun = 2 * kPi * (days / yearDays);
  const double lst = hourSun + raSun;  // local sidereal angle: the right ascension on the meridian
  const double phi = kLatitudeDeg * kPi / 180;
  const DVec3 E{1, 0, 0}, P{0, std::sin(phi), -std::cos(phi)}, Q{0, std::cos(phi), std::sin(phi)};
  const double c = std::cos(lst), sn = std::sin(lst);
  s.ex = {c * Q.x - sn * E.x, c * Q.y - sn * E.y, c * Q.z - sn * E.z};
  s.ey = P;
  s.ez = {-(sn * Q.x + c * E.x), -(sn * Q.y + c * E.y), -(sn * Q.z + c * E.z)};
  auto at = [&](double ra, double dec) {
    return s.toLocal({std::cos(dec) * std::cos(ra), std::sin(dec), -std::cos(dec) * std::sin(ra)});
  };
  s.sun = at(raSun, eclipticDec(raSun));
  // The moon starts full and runs ahead of the sun round the ecliptic, a whole turn every cycle (so a winter full moon,
  // opposite the low sun, rides high); it wanders a little north and south of the ecliptic.
  const double phase = std::fmod(days / kMoonDays + 0.5, 1.0);
  s.moonPhase = float(phase);
  s.moonLit = float(0.5 * (1 - std::cos(2 * kPi * phase)));
  const double raMoon = raSun + 2 * kPi * phase;
  s.moon = at(raMoon, eclipticDec(raMoon) + 5.0 * kRad * std::sin(2 * kPi * days / 27.3));
  return s;
}

const char* moonPhaseName(float p) {
  static const char* const kNames[8] = {"New moon",  "Waxing crescent", "First quarter", "Waxing gibbous",
                                        "Full moon", "Waning gibbous",  "Last quarter",  "Waning crescent"};
  int i = int(std::floor(double(p) * 8 + 0.5)) % 8;
  if (i < 0) i += 8;
  return kNames[i];
}

}  // namespace pb::survival
