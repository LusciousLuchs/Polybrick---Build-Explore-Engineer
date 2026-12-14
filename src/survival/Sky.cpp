#include "survival/Sky.hpp"

#include <cmath>

namespace pb::survival {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

SkyState skyAt(double time, double daySeconds) {
  SkyState s;
  const double days = daySeconds > 0 ? time / daySeconds : 0;
  s.day = int(std::floor(days));
  const double tod = days - std::floor(days);
  // The sun crosses the meridian at noon; its right ascension creeps round once a year.
  const double hourSun = (tod - 0.5) * 2 * kPi;
  const double raSun = 2 * kPi * (days / kYearDays);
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
  s.sun = at(raSun, 0);
  // The moon starts full and runs ahead of the sun round the sky, a whole turn every cycle; it wanders a little north
  // and south of the equator.
  const double phase = std::fmod(days / kMoonDays + 0.5, 1.0);
  s.moonPhase = float(phase);
  s.moonLit = float(0.5 * (1 - std::cos(2 * kPi * phase)));
  s.moon = at(raSun + 2 * kPi * phase, 5.0 * kPi / 180 * std::sin(2 * kPi * days / 27.3));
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
