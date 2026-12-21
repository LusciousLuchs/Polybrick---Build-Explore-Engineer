// src/world/Waves.hpp/.cpp. The sea's surface: swell from a world's prevailing wind, shared by the water shader and by
// anything that floats.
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
namespace PolyBrick;

public static partial class world {
	public struct WaveTrain {
		public float dirX = 1, dirZ = 0;  // unit direction of travel
		public float k = 0.3f;            // wavenumber, radians per metre (2 pi / wavelength)
		public float omega = 1.7f;        // radians per second
		public float amp = 0.1f;          // metres, at sea state 1
		public float phase0 = 0;          // radians
		public WaveTrain() {}
	}

	public sealed class Waves {
		public const int kTrains = 4, kRipples = 4;
		public const double kGravity = 9.81;

		public Waves(ulong seed = 0) {
			seed_ = seed;
			double wind = noise.unit(noise.hash(seed, WavesL.kWindSalt, 0, 0)) * WavesL.kTwoPi;
			windX_ = (float)sin(wind);
			windZ_ = (float)cos(wind);
			for (int i = 0; i < kTrains; ++i)
				trains_[i] = WavesL.makeTrain(wind, WavesL.kSwell[i], noise.unit(noise.hash(seed, WavesL.kPhaseSalt, i, 0)) * WavesL.kTwoPi);
			for (int i = 0; i < kRipples; ++i)
				ripples_[i] = WavesL.makeTrain(wind, WavesL.kRipple[i], noise.unit(noise.hash(seed, WavesL.kPhaseSalt, i, 1)) * WavesL.kTwoPi);
		}

		public IReadOnlyList<WaveTrain> trains() => trains_;
		public IReadOnlyList<WaveTrain> ripples() => ripples_;
		// The prevailing wind: the swell runs downwind (unit vector).
		public float windX() => windX_;
		public float windZ() => windZ_;

		// How rough the sea is at world time t (seconds): a slow swing between calm (about 0.45) and rough (about 1.5)
		// over hours. Multiplies every train's amplitude.
		public double seaState(double t) {
			// Smoothly from one random state to the next; calm more often than rough.
			double u = t / WavesL.kSeaStateStep;
			double f = floor(u);
			long i = (long)f;
			double at(long k) {
				double r = noise.unit(noise.hash(seed_, WavesL.kSeaStateSalt, k, 0));
				return 0.45 + 1.05 * r * sqrt(r);
			}
			return at(i) + (at(i + 1) - at(i)) * noise.fade(u - f);
		}

		// The highest the swell can reach above (or below) sea level at full scale and sea state 1.
		public double maxAmplitude() {
			double a = 0;
			foreach (WaveTrain w in trains_) a += (double)w.amp;
			return a;
		}

		// The surface's height above sea level (metres) at (x, z) and world time t, for local strength `scale`.
		public double height(double x, double z, double t, double scale = 1.0) {
			if (scale <= 0) return 0;
			double h = 0;
			foreach (WaveTrain w in trains_) h += (double)w.amp * sin(WavesL.phase(w, x, z, t));
			return h * scale * seaState(t);
		}

		// Its slope (dh/dx, dh/dz) there.
		public void slope(double x, double z, double t, double scale, out double dx, out double dz) {
			dx = dz = 0;
			if (scale <= 0) return;
			foreach (WaveTrain w in trains_) {
				double c = (double)w.amp * (double)w.k * cos(WavesL.phase(w, x, z, t));
				dx += c * (double)w.dirX;
				dz += c * (double)w.dirZ;
			}
			double s = scale * seaState(t);
			dx *= s;
			dz *= s;
		}

		// Phase of each train at the origin (ox, oz) and time t, wrapped to [0, 2 pi): what the shader adds to k (d . p)
		// for p relative to the origin.
		public float phaseAt(int train, double ox, double oz, double t) => (float)WavesL.wrap(WavesL.phase(trains_[train], ox, oz, t));
		public float ripplePhaseAt(int ripple, double ox, double oz, double t) => (float)WavesL.wrap(WavesL.phase(ripples_[ripple], ox, oz, t));

		// Local strength of the swell from the water's depth (metres) and whether it's a river or lake: full from 2.5 m
		// down, nothing at the waterline, and a fifth as much on rivers and lakes.
		public static float waveScale(float depthM, bool inland) {
			float s = (float)noise.smoothstep(0.1, 2.5, (double)depthM);
			return inland ? s * 0.2f : s;
		}

		readonly ulong seed_;
		readonly WaveTrain[] trains_ = new WaveTrain[kTrains];
		readonly WaveTrain[] ripples_ = new WaveTrain[kRipples];
		readonly float windX_ = 1, windZ_ = 0;
	}

	// What the water is like at one spot: how deep, whether it's a river or lake, which way it flows, and so how much
	// swell it has. For the renderer (sampled on a grid) and for whatever swims or floats there.
	public struct WaterPoint {
		public bool water = false;   // open water at sea level here (not land, not under ice)
		public bool frozen = false;  // ice on top today
		public float depthM = 0;     // down to the bed
		public bool inland = false;  // a river or lake rather than the sea
		public float flowX = 0, flowZ = 0;  // the current, metres per second (rivers only)
		public float scale = 0;      // the swell's local strength (Waves.waveScale), 0 under ice
		public WaterPoint() {}
	}

	// From the terrain as it is now (edits and today's ice included). `withRiver`: also ask the generator about rivers
	// (a few microseconds); without it, inland and the current stay unset.
	public static WaterPoint waterPoint(Terrain terrain, double x, double z, bool withRiver = true) {
		var w = new WaterPoint();
		long cx = (long)floor(x / kCellM), cz = (long)floor(z / kCellM);
		Column col = terrain.column(cx, cz);
		if (col.height > 0 || !terrain.water(cx, -1, cz)) return w;
		w.depthM = (float)(-(double)col.height * kPlateM);
		if (terrain.frozenOver(cx, cz) && terrain.cell(cx, kIceY, cz) == Mat.Ice) {
			w.frozen = true;
			return w;
		}
		w.water = true;
		if (withRiver) {
			WorldGen.River r = terrain.generator().river(x, z);
			w.inland = r.bank < 0;
			riverCurrent(r.width, r.bank, r.delta, r.flowX, r.flowZ, out w.flowX, out w.flowZ);
		}
		w.scale = Waves.waveScale(w.depthM, w.inland);
		return w;
	}

	// The current in a river at this spot, from the generator's river (metres per second; zero outside rivers).
	public static void riverCurrent(double width, double bank, double delta, double dirX, double dirZ, out float vx, out float vz) {
		vx = vz = 0;
		if (bank >= 0 || width <= 0) return;
		// Faster on big rivers and mid-stream, slow across a delta's flats and in lakes (no direction there).
		double half = width * 0.5;
		double mid = clamp(-bank / half, 0.0, 1.0);
		double speed = min(0.3 + width / 120.0, 1.5) * (0.4 + 0.6 * mid) * (1.0 - 0.6 * clamp(delta, 0.0, 1.0));
		vx = (float)(dirX * speed);
		vz = (float)(dirZ * speed);
	}
}

static class WavesL {
	public const double kTwoPi = 6.283185307179586;
	public const ulong kWindSalt = 5151, kSeaStateSalt = 5252, kPhaseSalt = 5353;
	public const double kSeaStateStep = 900.0;  // seconds between independent sea states

	// Direction off the wind (radians), wavelength (m) and amplitude (m) of each swell train: one long swell, two
	// shorter ones off to either side, and a short chop.
	public static readonly double[][] kSwell = { new[] { 0.0, 26.0, 0.15 }, new[] { 0.5, 15.0, 0.09 }, new[] { -0.65, 8.5, 0.055 }, new[] { 1.15, 4.7, 0.03 } };
	// Ripples: each tilts the surface by about the same amount (k A = 0.033).
	public static readonly double[][] kRipple = { new[] { 0.3, 1.9, 0.010 }, new[] { -0.8, 1.23, 0.0065 }, new[] { 1.6, 0.77, 0.004 }, new[] { -2.2, 0.49, 0.0026 } };

	public static world.WaveTrain makeTrain(double windAngle, double[] spec, double phase) {
		var w = new world.WaveTrain();
		double a = windAngle + spec[0];
		w.dirX = (float)G.sin(a);
		w.dirZ = (float)G.cos(a);
		w.k = (float)(kTwoPi / spec[1]);
		w.omega = (float)G.sqrt(world.Waves.kGravity * (double)w.k);
		w.amp = (float)spec[2];
		w.phase0 = (float)phase;
		return w;
	}

	public static double wrap(double a) {
		a = G.fmod(a, kTwoPi);
		return a < 0 ? a + kTwoPi : a;
	}

	// k (d . (x, z)) - w t + phi, in double, from the same float constants the shader gets.
	public static double phase(world.WaveTrain w, double x, double z, double t) =>
		(double)w.k * ((double)w.dirX * x + (double)w.dirZ * z) - (double)w.omega * t + (double)w.phase0;
}
