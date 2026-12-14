#include "world/Waves.hpp"

#include <algorithm>
#include <cmath>

#include "world/Climate.hpp"
#include "world/Noise.hpp"
#include "world/Terrain.hpp"
#include "world/WorldGen.hpp"

namespace pb::world {

namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr std::uint64_t kWindSalt = 5151, kSeaStateSalt = 5252, kPhaseSalt = 5353;
constexpr double kSeaStateStep = 900.0;  // seconds between independent sea states

// Direction off the wind (radians), wavelength (m) and amplitude (m) of each swell train: one long swell, two
// shorter ones off to either side, and a short chop.
constexpr double kSwell[Waves::kTrains][3] = {{0.0, 26.0, 0.15}, {0.5, 15.0, 0.09}, {-0.65, 8.5, 0.055}, {1.15, 4.7, 0.03}};
// Ripples: each tilts the surface by about the same amount (k A = 0.033).
constexpr double kRipple[Waves::kRipples][3] = {{0.3, 1.9, 0.010}, {-0.8, 1.23, 0.0065}, {1.6, 0.77, 0.004}, {-2.2, 0.49, 0.0026}};

WaveTrain makeTrain(double windAngle, const double spec[3], double phase) {
  WaveTrain w;
  const double a = windAngle + spec[0];
  w.dirX = float(std::sin(a));
  w.dirZ = float(std::cos(a));
  w.k = float(kTwoPi / spec[1]);
  w.omega = float(std::sqrt(Waves::kGravity * double(w.k)));
  w.amp = float(spec[2]);
  w.phase0 = float(phase);
  return w;
}

double wrap(double a) {
  a = std::fmod(a, kTwoPi);
  return a < 0 ? a + kTwoPi : a;
}

// k (d . (x, z)) - w t + phi, in double, from the same float constants the shader gets.
double phase(const WaveTrain& w, double x, double z, double t) {
  return double(w.k) * (double(w.dirX) * x + double(w.dirZ) * z) - double(w.omega) * t + double(w.phase0);
}

}  // namespace

Waves::Waves(std::uint64_t seed) : seed_(seed) {
  const double wind = noise::unit(noise::hash(seed, kWindSalt, 0, 0)) * kTwoPi;
  windX_ = float(std::sin(wind));
  windZ_ = float(std::cos(wind));
  for (int i = 0; i < kTrains; ++i)
    trains_[std::size_t(i)] = makeTrain(wind, kSwell[i], noise::unit(noise::hash(seed, kPhaseSalt, i, 0)) * kTwoPi);
  for (int i = 0; i < kRipples; ++i)
    ripples_[std::size_t(i)] = makeTrain(wind, kRipple[i], noise::unit(noise::hash(seed, kPhaseSalt, i, 1)) * kTwoPi);
}

double Waves::seaState(double t) const {
  // Smoothly from one random state to the next; calm more often than rough.
  const double u = t / kSeaStateStep;
  const double f = std::floor(u);
  const std::int64_t i = std::int64_t(f);
  auto at = [&](std::int64_t k) {
    const double r = noise::unit(noise::hash(seed_, kSeaStateSalt, k, 0));
    return 0.45 + 1.05 * r * std::sqrt(r);
  };
  return at(i) + (at(i + 1) - at(i)) * noise::fade(u - f);
}

double Waves::maxAmplitude() const {
  double a = 0;
  for (const WaveTrain& w : trains_) a += double(w.amp);
  return a;
}

double Waves::height(double x, double z, double t, double scale) const {
  if (scale <= 0) return 0;
  double h = 0;
  for (const WaveTrain& w : trains_) h += double(w.amp) * std::sin(phase(w, x, z, t));
  return h * scale * seaState(t);
}

void Waves::slope(double x, double z, double t, double scale, double& dx, double& dz) const {
  dx = dz = 0;
  if (scale <= 0) return;
  for (const WaveTrain& w : trains_) {
    const double c = double(w.amp) * double(w.k) * std::cos(phase(w, x, z, t));
    dx += c * double(w.dirX);
    dz += c * double(w.dirZ);
  }
  const double s = scale * seaState(t);
  dx *= s;
  dz *= s;
}

float Waves::phaseAt(int train, double ox, double oz, double t) const {
  return float(wrap(phase(trains_[std::size_t(train)], ox, oz, t)));
}

float Waves::ripplePhaseAt(int ripple, double ox, double oz, double t) const {
  return float(wrap(phase(ripples_[std::size_t(ripple)], ox, oz, t)));
}

float Waves::waveScale(float depthM, bool inland) {
  const float s = float(noise::smoothstep(0.1, 2.5, double(depthM)));
  return inland ? s * 0.2f : s;
}

void riverCurrent(double width, double bank, double delta, double dirX, double dirZ, float& vx, float& vz) {
  vx = vz = 0;
  if (bank >= 0 || width <= 0) return;
  // Faster on big rivers and mid-stream, slow across a delta's flats and in lakes (no direction there).
  const double half = width * 0.5;
  const double mid = std::clamp(-bank / half, 0.0, 1.0);
  const double speed = std::min(0.3 + width / 120.0, 1.5) * (0.4 + 0.6 * mid) * (1.0 - 0.6 * std::clamp(delta, 0.0, 1.0));
  vx = float(dirX * speed);
  vz = float(dirZ * speed);
}

WaterPoint waterPoint(const Terrain& terrain, double x, double z, bool withRiver) {
  WaterPoint w;
  const std::int64_t cx = std::int64_t(std::floor(x / kCellM)), cz = std::int64_t(std::floor(z / kCellM));
  const Column col = terrain.column(cx, cz);
  if (col.height > 0 || !terrain.water(cx, -1, cz)) return w;
  w.depthM = float(-double(col.height) * kPlateM);
  if (terrain.frozenOver(cx, cz) && terrain.cell(cx, kIceY, cz) == Mat::Ice) {
    w.frozen = true;
    return w;
  }
  w.water = true;
  if (withRiver) {
    const WorldGen::River r = terrain.generator().river(x, z);
    w.inland = r.bank < 0;
    riverCurrent(r.width, r.bank, r.delta, r.flowX, r.flowZ, w.flowX, w.flowZ);
  }
  w.scale = Waves::waveScale(w.depthM, w.inland);
  return w;
}

}  // namespace pb::world
