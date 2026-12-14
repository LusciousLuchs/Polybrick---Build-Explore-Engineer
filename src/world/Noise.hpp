// Deterministic noise for world generation. Every value is a pure function of (seed, salt, coordinates): no state,
// no global random generator, so chunks generate identically in any order and on any thread.
#pragma once

#include <cmath>
#include <cstdint>

namespace pb::noise {

constexpr std::uint64_t mix64(std::uint64_t z) {
  z += 0x9E3779B97F4A7C15ull;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}

constexpr std::uint64_t hash(std::uint64_t seed, std::uint64_t salt, std::int64_t x, std::int64_t z) {
  return mix64(seed ^ mix64(salt ^ mix64(std::uint64_t(x) ^ mix64(std::uint64_t(z)))));
}

// A uniform value in [0, 1).
inline double unit(std::uint64_t h) { return double(h >> 11) * (1.0 / 9007199254740992.0); }

inline double fade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }

// The direction of the gradient at a lattice point whose hash is h. Working out its cosine and sine is most of the
// cost of the noise, and neighbouring columns ask for the same points over and over, so each thread remembers the
// last few thousand. Keyed on the hash itself, so the numbers are exactly the same either way.
struct GradientSlot {
  std::uint64_t h;
  double c, s;  // both 0: empty (a direction can't have both)
};
inline GradientSlot* gradientCache() {
  static thread_local GradientSlot cache[4096];  // zeroed: no constructor to run
  return cache;  // fetched once per noise sample: some compilers make each thread_local access a call
}
inline void gradientDir(GradientSlot* cache, std::uint64_t h, double& c, double& s) {
  GradientSlot& e = cache[h & 4095];
  if (e.h != h || (e.c == 0 && e.s == 0)) {
    const double a = unit(h) * 6.283185307179586;
    e = {h, std::cos(a), std::sin(a)};
  }
  c = e.c;
  s = e.s;
}

// 2D gradient noise in about [-1, 1].
inline double gradient(std::uint64_t seed, std::uint64_t salt, double x, double z) {
  const double fx = std::floor(x), fz = std::floor(z);
  const std::int64_t ix = std::int64_t(fx), iz = std::int64_t(fz);
  const double dx = x - fx, dz = z - fz;
  GradientSlot* cache = gradientCache();
  auto grad = [&](std::int64_t gx, std::int64_t gz, double px, double pz) {
    double c, s;
    gradientDir(cache, hash(seed, salt, gx, gz), c, s);
    return c * px + s * pz;
  };
  const double n00 = grad(ix, iz, dx, dz), n10 = grad(ix + 1, iz, dx - 1, dz);
  const double n01 = grad(ix, iz + 1, dx, dz - 1), n11 = grad(ix + 1, iz + 1, dx - 1, dz - 1);
  const double u = fade(dx), v = fade(dz);
  const double a = n00 + (n10 - n00) * u, b = n01 + (n11 - n01) * u;
  return (a + (b - a) * v) * 1.41421356;
}

// Fractal sum of octaves, normalised to about [-1, 1].
inline double fbm(std::uint64_t seed, std::uint64_t salt, double x, double z, int octaves, double gain = 0.5) {
  double sum = 0, amp = 1, norm = 0, f = 1;
  for (int i = 0; i < octaves; ++i) {
    sum += gradient(seed, salt + std::uint64_t(i) * 7919, x * f, z * f) * amp;
    norm += amp;
    amp *= gain;
    f *= 2.03;
  }
  return sum / norm;
}

// Ridged noise in [0, 1]: sharp crests where the noise crosses zero, for mountain ranges.
inline double ridged(std::uint64_t seed, std::uint64_t salt, double x, double z, int octaves) {
  double sum = 0, amp = 1, norm = 0, f = 1, weight = 1;
  for (int i = 0; i < octaves; ++i) {
    double n = 1.0 - std::fabs(gradient(seed, salt + std::uint64_t(i) * 104729, x * f, z * f));
    n *= n;
    n *= weight;
    weight = std::fmin(1.0, n * 1.6);
    sum += n * amp;
    norm += amp;
    amp *= 0.5;
    f *= 2.07;
  }
  return sum / norm;
}

inline double smoothstep(double a, double b, double x) {
  const double t = std::fmin(1.0, std::fmax(0.0, (x - a) / (b - a)));
  return t * t * (3 - 2 * t);
}

}  // namespace pb::noise
