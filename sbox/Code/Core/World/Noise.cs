// src/world/Noise.hpp. Deterministic noise for world generation. Every value is a pure function of (seed, salt,
// coordinates): no state, no global random generator, so chunks generate identically in any order and on any thread.
namespace PolyBrick;

public static partial class noise {
	public static ulong mix64(ulong z) {
		z += 0x9E3779B97F4A7C15ul;
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ul;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBul;
		return z ^ (z >> 31);
	}

	public static ulong hash(ulong seed, ulong salt, long x, long z) => mix64(seed ^ mix64(salt ^ mix64((ulong)x ^ mix64((ulong)z))));

	// A uniform value in [0, 1).
	public static double unit(ulong h) => (double)(h >> 11) * (1.0 / 9007199254740992.0);

	public static double fade(double t) => t * t * t * (t * (t * 6 - 15) + 10);

	// The direction of the gradient at a lattice point whose hash is h. Working out its cosine and sine is most of the
	// cost of the noise, and neighbouring columns ask for the same points over and over, so each thread remembers the
	// last few thousand. Keyed on the hash itself, so the numbers are exactly the same either way.
	public struct GradientSlot {
		public ulong h;
		public double c, s;  // both 0: empty (a direction can't have both)
	}
	[ThreadStatic] static GradientSlot[] t_gradients;
	public static GradientSlot[] gradientCache() => t_gradients ??= new GradientSlot[4096];
	public static void gradientDir(GradientSlot[] cache, ulong h, out double c, out double s) {
		ref GradientSlot e = ref cache[h & 4095];
		if (e.h != h || (e.c == 0 && e.s == 0)) {
			double a = unit(h) * 6.283185307179586;
			e.h = h;
			e.c = cos(a);
			e.s = sin(a);
		}
		c = e.c;
		s = e.s;
	}

	// 2D gradient noise in about [-1, 1].
	public static double gradient(ulong seed, ulong salt, double x, double z) {
		double fx = floor(x), fz = floor(z);
		long ix = (long)fx, iz = (long)fz;
		double dx = x - fx, dz = z - fz;
		GradientSlot[] cache = gradientCache();
		double grad(long gx, long gz, double px, double pz) {
			gradientDir(cache, hash(seed, salt, gx, gz), out double c, out double s);
			return c * px + s * pz;
		}
		double n00 = grad(ix, iz, dx, dz), n10 = grad(ix + 1, iz, dx - 1, dz);
		double n01 = grad(ix, iz + 1, dx, dz - 1), n11 = grad(ix + 1, iz + 1, dx - 1, dz - 1);
		double u = fade(dx), v = fade(dz);
		double a = n00 + (n10 - n00) * u, b = n01 + (n11 - n01) * u;
		return (a + (b - a) * v) * 1.41421356;
	}

	// Fractal sum of octaves, normalised to about [-1, 1].
	public static double fbm(ulong seed, ulong salt, double x, double z, int octaves, double gain = 0.5) {
		double sum = 0, amp = 1, norm = 0, f = 1;
		for (int i = 0; i < octaves; ++i) {
			sum += gradient(seed, salt + (ulong)i * 7919, x * f, z * f) * amp;
			norm += amp;
			amp *= gain;
			f *= 2.03;
		}
		return sum / norm;
	}

	// Ridged noise in [0, 1]: sharp crests where the noise crosses zero, for mountain ranges.
	public static double ridged(ulong seed, ulong salt, double x, double z, int octaves) {
		double sum = 0, amp = 1, norm = 0, f = 1, weight = 1;
		for (int i = 0; i < octaves; ++i) {
			double n = 1.0 - fabs(gradient(seed, salt + (ulong)i * 104729, x * f, z * f));
			n *= n;
			n *= weight;
			weight = fmin(1.0, n * 1.6);
			sum += n * amp;
			norm += amp;
			amp *= 0.5;
			f *= 2.07;
		}
		return sum / norm;
	}

	public static double smoothstep(double a, double b, double x) {
		double t = fmin(1.0, fmax(0.0, (x - a) / (b - a)));
		return t * t * (3 - 2 * t);
	}
}
