// src/world/Topo.hpp/.cpp. Real-world terrain: patches of real elevation (data/world/topo, baked by
// tools/bake_topo.py from the open Terrain Tiles dataset) that the world generator scatters over the land, scaled down
// to brick size, so hills, glens, mesas and ranges have the shapes real ones have.
//
// A layer of patches is laid on a square grid of "drops" `spacing` metres apart. Each drop takes a patch, a turn and a
// mirroring, a height and a spot in the patch, all from the seed; it covers the square two spacings across round it,
// fading out to its edges (a tent), so every point is covered by four drops whose weights add up to one and no
// patch's own edge ever shows.
namespace PolyBrick;

public static partial class world {
	public enum TopoFamily : byte { Rolling, Hills, Highlands, Mountains, Canyon, Karst, Count }
	public const int kTopoFamilies = (int)TopoFamily.Count;
	public static string topoFamilyId(TopoFamily f) => (int)f < kTopoFamilies ? TopoL.kFamilyIds[(int)f] : "?";  // "rolling", ...
	public static bool topoFamilyFromId(string id, ref TopoFamily @out) {
		for (int i = 0; i < kTopoFamilies; ++i)
			if (id == TopoL.kFamilyIds[i]) {
				@out = (TopoFamily)i;
				return true;
			}
		return false;
	}

	public sealed class TopoPatch {
		public string id = "", name = "", place = "";
		public TopoFamily family = TopoFamily.Rolling;
		public int size = 0;
		public float metresPerPixel = 0, lowM = 0, highM = 0;
		public ushort[] h = Array.Empty<ushort>();  // size x size, rows north to south
		// Height 0..1 at pixel (u, v) (fractional), smooth (Catmull-Rom), clamped to the patch.
		public double sample(double u, double v) {
			if (size <= 0) return 0;
			double maxc = size - 1;
			u = clamp(u, 0.0, maxc);
			v = clamp(v, 0.0, maxc);
			int iu = min((int)u, size - 2), iv = min((int)v, size - 2);
			double tu = u - iu, tv = v - iv;
			double px(int x, int z) {
				x = clamp(x, 0, size - 1);
				z = clamp(z, 0, size - 1);
				return h[z * size + x] / 65535.0;
			}
			double r0 = 0, r1 = 0, r2 = 0, r3 = 0;
			for (int k = 0; k < 4; ++k) {
				int z = iv - 1 + k;
				double r = TopoL.cubic(px(iu - 1, z), px(iu, z), px(iu + 1, z), px(iu + 2, z), tu);
				if (k == 0) r0 = r; else if (k == 1) r1 = r; else if (k == 2) r2 = r; else r3 = r;
			}
			return clamp(TopoL.cubic(r0, r1, r2, r3, tv), 0.0, 1.0);
		}
	}

	public sealed class TopoLibrary {
		// Reads dir/patches.json and the .r16 files it names. A missing patches.json is not an error (no patches).
		public bool load(string dir, ref string errors) {
			patches_.Clear();
			foreach (var f in byFamily_) f.Clear();
			if (!files.exists(dir + "/patches.json")) return true;
			var doc = new json.Document();
			if (!doc.loadFile(dir + "/patches.json", ref errors)) return false;
			bool ok = true;
			foreach (json.Value p in doc.root().get("patches").items()) {
				var t = new TopoPatch();
				t.id = p.str("id");
				t.name = p.str("name", t.id);
				t.place = p.str("place");
				t.size = (int)p.integer("size", 256);
				t.metresPerPixel = (float)p.number("metresPerPixel", 30);
				t.lowM = (float)p.number("lowM", 0);
				t.highM = (float)p.number("highM", 0);
				if (!topoFamilyFromId(p.str("family"), ref t.family)) {
					errors += dir + "/patches.json: " + t.id + " has no known family\n";
					ok = false;
					continue;
				}
				if (G.empty(t.id) || t.size < 8 || t.size > 4096) {
					errors += dir + "/patches.json: a patch has no id or a bad size\n";
					ok = false;
					continue;
				}
				byte[] raw = files.readBytes(dir + "/" + t.id + ".r16");
				t.h = new ushort[t.size * t.size];
				if (raw == null || raw.Length < t.h.Length * 2) {
					errors += dir + "/" + t.id + ".r16: missing or short\n";
					ok = false;
					continue;
				}
				for (int i = 0; i < t.h.Length; ++i) t.h[i] = (ushort)(raw[2 * i] | (raw[2 * i + 1] << 8));
				byFamily_[(int)t.family].Add(patches_.Count);
				patches_.Add(t);
			}
			return ok;
		}
		public bool empty() => patches_.Count == 0;
		public List<TopoPatch> patches() => patches_;
		public List<int> family(TopoFamily f) => byFamily_[(int)f];

		readonly List<TopoPatch> patches_ = new();
		readonly List<int>[] byFamily_ = Enumerable.Range(0, kTopoFamilies).Select(_ => new List<int>()).ToArray();
	}

	// One drop of a layer: which patch, how it's laid, and how high (metres at the patch's top).
	public struct TopoDrop {
		public int patch = -1;       // -1: nothing here
		public int turn = 0;         // 0..7: quarter turns, +4 mirrored
		public double u = 0, v = 0;  // the patch pixel at the drop's centre
		public double radiusPx = 0;  // pixels from the centre to the footprint's edge
		public double lo = 0, hi = 1;  // the patch's lowest and highest (0..1) inside the footprint: they map to 0 and amplitude
		public double amplitude = 0;
		public TopoDrop() {}
	}

	// Height in metres at world (mx, mz) from a layer of drops `spacing` metres apart. `drop(i, j)` decides each drop.
	public static double topoLayer(TopoLibrary lib, double mx, double mz, double spacing, Func<long, long, TopoDrop> drop) {
		if (lib.empty()) return 0;
		double gx = mx / spacing, gz = mz / spacing;
		double fi = floor(gx), fj = floor(gz);
		double fx = gx - fi, fz = gz - fj;
		double sum = 0, wsum = 0;
		for (int a = 0; a < 2; ++a)
			for (int b = 0; b < 2; ++b) {
				long i = (long)fi + a, j = (long)fj + b;
				double w = (a != 0 ? fx : 1 - fx) * (b != 0 ? fz : 1 - fz);
				w *= w * w;  // sharper, so a patch keeps its character instead of averaging into its neighbours
				if (w <= 1e-9) continue;
				TopoDrop d = drop(i, j);
				if (d.patch < 0) {
					wsum += w;
					continue;
				}
				sum += w * topoDropHeight(lib, d, mx - i * spacing, mz - j * spacing, spacing);
				wsum += w;
			}
		return wsum > 0 ? sum / wsum : 0;
	}

	public static double topoDropHeight(TopoLibrary lib, TopoDrop d, double dx, double dz, double spacing) {
		TopoPatch p = lib.patches()[d.patch];
		// Footprint coordinates, -1..1 across the square two spacings wide, then turned and mirrored.
		double a = dx / spacing, b = dz / spacing;
		if ((d.turn & 4) != 0) a = -a;
		for (int k = 0; k < (d.turn & 3); ++k) {
			double t = a;
			a = -b;
			b = t;
		}
		double h = (p.sample(d.u + a * d.radiusPx, d.v + b * d.radiusPx) - d.lo) / max(1e-6, d.hi - d.lo);
		return d.amplitude * clamp(h, 0.0, 1.0);
	}

	// Finds the drop's lo and hi (call once, when making a drop).
	public static void topoFitDrop(TopoLibrary lib, ref TopoDrop d) {
		if (d.patch < 0) return;
		TopoPatch p = lib.patches()[d.patch];
		double lo = 1, hi = 0;
		const int n = 14;
		for (int i = 0; i <= n; ++i)
			for (int j = 0; j <= n; ++j) {
				double v = p.sample(d.u + (2.0 * i / n - 1) * d.radiusPx, d.v + (2.0 * j / n - 1) * d.radiusPx);
				lo = min(lo, v);
				hi = max(hi, v);
			}
		d.lo = lo;
		d.hi = max(hi, lo + 0.02);  // a nearly flat window stays nearly flat
	}

	static class TopoL {
		public static readonly string[] kFamilyIds = { "rolling", "hills", "highlands", "mountains", "canyon", "karst" };
		public static double cubic(double p0, double p1, double p2, double p3, double t) =>
			p1 + 0.5 * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
	}
}
