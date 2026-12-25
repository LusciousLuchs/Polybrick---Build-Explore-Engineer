// src/render/NatureMesh.cpp, the part of the C++ NatureRenderer that needs no GPU: how a feature looks through the
// year and merging features' models into one mesh. Library is NatureRenderer::init and build without the drawing: it
// loads every feature's and station's OBJ files at their three levels of detail (art/nature/models, models_far,
// models_lod2) and merges a chunk's features for the middle and far distances. The s&box side (Code/Game/NatureView)
// turns these into models.
namespace PolyBrick;

public static partial class nature {
	// A model of a feature or station: one colour group of its OBJ files.
	public sealed class Model {
		public int mesh = -1;
		public compat.Color color = new(255, 255, 255, 255);
		public bool leaves = false;                // changes colour (or falls) with the seasons
		public byte seasons = world.kAllSeasons;   // only there in these (berries)
	}

	// One OBJ file's triangles: positions and normals (3 floats a vertex) and, when the file has vertex colours, a grey
	// per vertex (0..255) that multiplies the model's colour (foliage is dark inside and light at the tips).
	public sealed class Arrays {
		public List<float> pos = new(), nrm = new();
		public List<byte> shade = new();
	}

	public static bool loadObjArrays(string path, Arrays @out) {
		var obj = new scene.ObjMesh();
		string err = "";
		if (!scene.loadObj(path, obj, ref err) || obj.positions.Count == 0) return false;
		@out.pos = obj.positions;
		@out.nrm = obj.normals;
		if (@out.nrm.Count != @out.pos.Count) @out.nrm = new List<float>(new float[@out.pos.Count]);
		@out.shade = new List<byte>();
		if (obj.colors.Count == @out.pos.Count) {
			@out.shade.Capacity = @out.pos.Count / 3;
			for (int i = 0; i < obj.colors.Count; i += 3) @out.shade.Add((byte)lround(clamp(obj.colors[i], 0.0f, 1.0f) * 255.0f));
		}
		return true;
	}

	public static compat.Color mix(compat.Color a, compat.Color b, float t) {
		byte l(byte x, byte y) => (byte)lround(x + (y - x) * t);
		return new compat.Color(l(a.r, b.r), l(a.g, b.g), l(a.b, b.b), a.a);
	}

	static readonly compat.Color[] kAutumn = { new(214, 168, 50, 255), new(210, 112, 38, 255), new(176, 54, 38, 255), new(168, 128, 62, 255) };

	// A model's colour on a feature today; false if it isn't there (fallen leaves, berries out of season).
	public static bool look(world.FeatureDef d, Model m, in world.Feature f, out compat.Color c) {
		c = m.color;
		if ((m.seasons & f.inSeason) == 0) return false;
		if (!m.leaves || f.leaves == world.LeafStage.Green) return true;
		// Each tree its own autumn colour, from its id.
		ulong h = noise.mix64(f.id * 0x9e3779b97f4a7c15ul + 7);
		compat.Color fall = kAutumn[h % 4];
		var straw = new compat.Color(172, 150, 92, 255);
		bool withers = d.foliage == world.Foliage.Withers;
		switch (f.leaves) {
			case world.LeafStage.Budding: c = mix(m.color, new compat.Color(168, 204, 96, 255), 0.55f); return true;
			case world.LeafStage.Turning: c = withers ? mix(m.color, straw, 0.5f) : mix(m.color, fall, (h >> 8) % 3 == 0 ? 0.15f : 0.6f); return true;
			case world.LeafStage.Autumn: c = withers ? mix(m.color, straw, 0.75f) : fall; return true;
			case world.LeafStage.Bare: c = straw; return withers;  // deciduous leaves have fallen
			default: return true;
		}
	}

	// Where a feature stands, relative to `o` (the renderer's origin, or a chunk's corner for a merged mesh).
	public static compat.Matrix featureMatrix(in world.Feature f, DVec3 o) =>
		compat.MatrixMultiply(compat.MatrixMultiply(compat.MatrixScale(f.scale, f.scale, f.scale), compat.MatrixRotateY(f.yaw)),
		                      compat.MatrixTranslate((float)(f.x - o.x), (float)(f.y - o.y), (float)(f.z - o.z)));

	// Adds one model of a feature, placed relative to `corner` and coloured `mc` (times its shade), to a merged mesh.
	public static void append(Arrays a, in world.Feature f, DVec3 corner, compat.Color mc, List<float> pos, List<float> nrm,
	                          List<byte> col) {
		compat.Matrix t = featureMatrix(f, corner), rot = compat.MatrixRotateY(f.yaw);
		List<float> P = a.pos, N = a.nrm;
		List<byte> S = a.shade;
		for (int i = 0; i + 2 < P.Count; i += 3) {
			compat.Vector3 p = compat.Vector3Transform(new compat.Vector3(P[i], P[i + 1], P[i + 2]), t);
			compat.Vector3 n = compat.Vector3Transform(new compat.Vector3(N[i], N[i + 1], N[i + 2]), rot);
			pos.Add(p.x); pos.Add(p.y); pos.Add(p.z);
			nrm.Add(n.x); nrm.Add(n.y); nrm.Add(n.z);
			if (S.Count == 0) {
				col.Add(mc.r); col.Add(mc.g); col.Add(mc.b); col.Add(255);
			} else {
				uint g = S[i / 3];
				col.Add((byte)(mc.r * g / 255)); col.Add((byte)(mc.g * g / 255)); col.Add((byte)(mc.b * g / 255)); col.Add(255);
			}
		}
	}

	// One colour group's file at each level of detail (0 near, 1 middle, 2 far).
	public sealed class Lods {
		public readonly Arrays[] cpu = { new(), new(), new() };
		public readonly bool[] has = new bool[3];
	}

	// Every feature's and station's models (NatureRenderer::init without the GPU).
	public sealed class Library {
		public readonly List<Lods> meshes = new();
		public readonly List<string> paths = new();   // each mesh's file (its near level), by mesh id
		public readonly List<List<Model>> features = new(), stations = new(), stationsLit = new();
		readonly Dictionary<string, int> byPath_ = new();
		world.FeatureLibrary defs_;

		public world.FeatureLibrary defs() => defs_;

		// The other levels live in models_far/ and models_lod2/ next to models/.
		public int meshFor(string rel, ref string errors) {
			if (byPath_.TryGetValue(rel, out int found)) return found;
			var l = new Lods();
			string[] dirs = { "/models/", "/models_far/", "/models_lod2/" };
			for (int k = 0; k < 3; ++k) {
				string p = rel;
				if (k > 0) {
					int at = p.IndexOf(dirs[0], StringComparison.Ordinal);
					if (at < 0) continue;
					p = p.Substring(0, at) + dirs[k] + p.Substring(at + dirs[0].Length);
				}
				if (!loadObjArrays(p, l.cpu[k])) continue;
				l.has[k] = true;
			}
			if (!l.has[0] && !l.has[1]) errors += rel + ": can't load\n";
			int id = meshes.Count;
			meshes.Add(l);
			paths.Add(rel);
			byPath_[rel] = id;
			return id;
		}

		public bool init(world.FeatureLibrary features, survival.Rules rules, ref string errors) {
			defs_ = features;
			meshes.Clear(); paths.Clear(); byPath_.Clear(); this.features.Clear(); stations.Clear(); stationsLit.Clear();
			string errs = errors;
			foreach (world.FeatureDef d in features.defs()) {
				var ms = new List<Model>();
				foreach (world.FeatureModel fm in d.models)
					ms.Add(new Model { mesh = meshFor(fm.mesh, ref errs), color = new compat.Color(fm.r, fm.g, fm.b, 255), leaves = fm.leaves, seasons = fm.seasons });
				this.features.Add(ms);
			}
			if (rules != null)
				foreach (survival.StationDef d in rules.stations()) {
					var ms = new List<Model>();
					var lit = new List<Model>();
					foreach (survival.StationModel sm in d.models) ms.Add(new Model { mesh = meshFor(sm.mesh, ref errs), color = new compat.Color(sm.r, sm.g, sm.b, 255) });
					foreach (survival.StationModel sm in d.modelsLit) lit.Add(new Model { mesh = meshFor(sm.mesh, ref errs), color = new compat.Color(sm.r, sm.g, sm.b, 255) });
					stations.Add(ms);
					stationsLit.Add(lit);
				}
			bool ok = errs == errors;
			errors = errs;
			return ok;
		}

		// A chunk's features merged into one mesh at a level of detail (1 middle, 2 far), relative to the chunk's corner
		// (NatureRenderer::build). `dropSmall`: leave out what's under a metre tall (grass, stones).
		public world.MeshArrays merge(List<world.Feature> list, DVec3 corner, int lod, bool dropSmall) {
			var @out = new world.MeshArrays();
			foreach (world.Feature f in list) {
				if (f.def >= features.Count) continue;
				world.FeatureDef def = defs_.def(f.def);
				if (def.height * f.scale < 1.0f && dropSmall) continue;
				foreach (Model m in features[f.def]) {
					if (m.mesh < 0) continue;
					Lods l = meshes[m.mesh];
					// A group with nothing at this level (berries, crystals far away) just isn't there.
					int k = l.has[lod] ? lod : lod == 1 && l.has[2] ? 2 : -1;
					if (k < 0) continue;
					if (!look(def, m, f, out compat.Color mc)) continue;
					append(l.cpu[k], f, corner, mc, @out.pos, @out.nrm, @out.col);
				}
			}
			return @out;
		}
	}
}
