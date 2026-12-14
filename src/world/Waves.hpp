// The sea's surface: swell from a world's prevailing wind, shared by the water shader and by anything that floats.
//
// The height is a sum of four wave trains, h = scale x seaState(t) x sum A_i sin(k_i (d_i . p) - w_i t + phi_i), each
// with its own direction d_i, wavenumber k_i and amplitude A_i, moving at the speed deep water gives it (w = sqrt(g k)).
// The renderer moves the same sum onto the GPU: for a floating origin o it hands the shader each train's phase at o,
// k_i (d_i . o) - w_i t + phi_i (worked out here in double precision, wrapped to one turn), so positions relative to
// o stay small and the waves line up exactly with what physics sees.
//
// `scale` is the local strength: 1 on open water deep enough for full swell, falling to 0 in the shallows at the
// shore, and low on rivers and lakes (waveScale). Ripples are a second, finer set that only tilts the surface for
// shading; nothing floats on them.
#pragma once

#include <array>
#include <cstdint>

namespace pb::world {

class Terrain;

struct WaveTrain {
  float dirX = 1, dirZ = 0;  // unit direction of travel
  float k = 0.3f;            // wavenumber, radians per metre (2 pi / wavelength)
  float omega = 1.7f;        // radians per second
  float amp = 0.1f;          // metres, at sea state 1
  float phase0 = 0;          // radians
};

class Waves {
 public:
  static constexpr int kTrains = 4, kRipples = 4;
  static constexpr double kGravity = 9.81;

  explicit Waves(std::uint64_t seed = 0);

  const std::array<WaveTrain, kTrains>& trains() const { return trains_; }
  const std::array<WaveTrain, kRipples>& ripples() const { return ripples_; }
  // The prevailing wind: the swell runs downwind (unit vector).
  float windX() const { return windX_; }
  float windZ() const { return windZ_; }

  // How rough the sea is at world time t (seconds): a slow swing between calm (about 0.45) and rough (about 1.5)
  // over hours. Multiplies every train's amplitude.
  double seaState(double t) const;
  // The highest the swell can reach above (or below) sea level at full scale and sea state 1.
  double maxAmplitude() const;

  // The surface's height above sea level (metres) at (x, z) and world time t, for local strength `scale`.
  double height(double x, double z, double t, double scale = 1.0) const;
  // Its slope (dh/dx, dh/dz) there.
  void slope(double x, double z, double t, double scale, double& dx, double& dz) const;

  // Phase of each train at the origin (ox, oz) and time t, wrapped to [0, 2 pi): what the shader adds to
  // k (d . p) for p relative to the origin.
  float phaseAt(int train, double ox, double oz, double t) const;
  float ripplePhaseAt(int ripple, double ox, double oz, double t) const;

  // Local strength of the swell from the water's depth (metres) and whether it's a river or lake: full from 2.5 m
  // down, nothing at the waterline, and a fifth as much on rivers and lakes.
  static float waveScale(float depthM, bool inland);

 private:
  std::uint64_t seed_;
  std::array<WaveTrain, kTrains> trains_;
  std::array<WaveTrain, kRipples> ripples_;
  float windX_ = 1, windZ_ = 0;
};

// What the water is like at one spot: how deep, whether it's a river or lake, which way it flows, and so how much
// swell it has. For the renderer (sampled on a grid) and for whatever swims or floats there.
struct WaterPoint {
  bool water = false;   // open water at sea level here (not land, not under ice)
  bool frozen = false;  // ice on top today
  float depthM = 0;     // down to the bed
  bool inland = false;  // a river or lake rather than the sea
  float flowX = 0, flowZ = 0;  // the current, metres per second (rivers only)
  float scale = 0;      // the swell's local strength (Waves::waveScale), 0 under ice
};
// From the terrain as it is now (edits and today's ice included). `withRiver`: also ask the generator about rivers
// (a few microseconds); without it, inland and the current stay unset.
WaterPoint waterPoint(const Terrain& terrain, double x, double z, bool withRiver = true);
// The current in a river at this spot, from the generator's river (metres per second; zero outside rivers).
void riverCurrent(double width, double bank, double delta, double dirX, double dirZ, float& vx, float& vz);

}  // namespace pb::world
