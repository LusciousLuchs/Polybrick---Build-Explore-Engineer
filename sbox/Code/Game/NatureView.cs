// Trees, bushes, rocks, ores and workstations as s&box models, on render/NatureRenderer's plan. In chunks near the
// camera each feature is its own object, studs and all; further off a chunk's features are merged into one model (the
// core's nature.Library), stud-less in the middle distance and as big blocks far off; past the nature distance there's
// nothing. A chunk is built again only when what it shows changes (its features, their looks today, or its detail),
// nearest first, within a few milliseconds a frame. Colour is in the vertices (polybrick_vertex.shader), so a model is
// made once for each colour it's seen in (a leaf colour per season, an autumn colour per tree, a highlight).
using Sandbox;

namespace PolyBrick;

public sealed class NatureView {
	static readonly double kChunkM = world.kChunkCells * world.kCellM;

	public struct Ranges {
		public float near = 24;     // metres: features one by one, studded
		public float middle = 64;   // metres: merged stud-less models; beyond: merged blocks
		public float far = 200;     // metres: nothing beyond
		public float small = 45;    // metres: features under a metre tall (grass, stones) aren't shown beyond this
		public Ranges() {}
	}

	sealed class Chunk {
		public long cx, cz;
		public ulong signature;
		public int lod = -1;        // 0: one object a feature; 1, 2: merged
		public GameObject go;       // at the chunk's corner; its features or its merged model under it
		public int triangles;
		public bool seen;
	}
	sealed class StationView {
		public ulong signature;
		public DVec3 base_;         // metres: the base centre
		public GameObject go;
		public bool seen;
	}

	readonly nature.Library lib_ = new();
	readonly GameObject root_;
	readonly Dictionary<ulong, Chunk> chunks_ = new();
	readonly Dictionary<(int mesh, int lod, uint rgba), Model> models_ = new();
	readonly Dictionary<uint, StationView> stations_ = new();
	readonly List<(float priority, ulong key, List<world.Feature> list, int lod, bool small, ulong signature)> jobs_ = new();
	int placedFor_ = -1;

	public readonly string errors = "";   // model files that couldn't be read
	public int Count => chunks_.Count;
	public int Triangles { get; private set; }
	public double BuildMs { get; private set; }   // the last frame's building time

	public NatureView(world.FeatureLibrary features, survival.Rules rules, GameObject root) {
		root_ = root;
		string e = "";
		lib_.init(features, rules, ref e);
		errors = e;
	}

	// The features of every chunk in `cache` (the client's featureCache_), seen from `cam`.
	public void update(Dictionary<ulong, List<world.Feature>> cache, DVec3 cam, Ranges rg, double budgetMs) {
		foreach (Chunk c in chunks_.Values) c.seen = false;
		jobs_.Clear();
		float half = (float)kChunkM * 0.71f;   // centre to corner
		foreach (var (key, list) in cache) {
			if (list.Count == 0) continue;
			long cx = (int)(uint)(key >> 32), cz = (int)(uint)key;
			double mx = (cx + 0.5) * kChunkM - cam.x, mz = (cz + 0.5) * kChunkM - cam.z;
			float d = (float)Math.Sqrt(mx * mx + mz * mz);
			if (d - half > rg.far) continue;
			int lod = d - half < rg.near ? 0 : d < rg.middle ? 1 : 2;
			bool small = d < rg.small;
			ulong sig = signature(list, lod, small);
			bool have = chunks_.TryGetValue(key, out Chunk c);
			if (have) {
				c.seen = true;
				if (c.signature == sig) continue;
			}
			// Missing chunks first, nearest first; then changes.
			jobs_.Add((d + (have ? 30f : 0f), key, list, lod, small, sig));
		}
		jobs_.Sort((a, b) => a.priority.CompareTo(b.priority));
		long t0 = System.Diagnostics.Stopwatch.GetTimestamp();
		double ms() => (System.Diagnostics.Stopwatch.GetTimestamp() - t0) * 1000.0 / System.Diagnostics.Stopwatch.Frequency;
		foreach (var j in jobs_) {
			if (ms() > budgetMs) break;
			build(j.key, j.list, j.lod, j.small, j.signature, cam, rg);
		}
		BuildMs = ms();

		// Chunks no longer in range (or no longer cached) go.
		List<ulong> gone = null;
		foreach (var (key, c) in chunks_)
			if (!c.seen) (gone ??= new()).Add(key);
		if (gone != null)
			foreach (ulong key in gone) { chunks_[key].go?.Destroy(); chunks_.Remove(key); }

		if (placedFor_ != Space.Moved) {
			placedFor_ = Space.Moved;
			foreach (Chunk c in chunks_.Values) place(c);
			foreach (StationView s in stations_.Values) s.go.WorldPosition = Space.ToWorld(s.base_);
		}
		int tris = 0;
		foreach (Chunk c in chunks_.Values) tris += c.triangles;
		Triangles = tris;
	}

	// The same signature the C++ renderer keeps: the detail, and every feature's id, kind and look today.
	static ulong signature(List<world.Feature> list, int lod, bool small) {
		ulong sig = 0xcbf29ce484222325ul;
		void mixIn(ulong v) { sig ^= v; sig *= 0x100000001b3ul; }
		mixIn((ulong)(uint)lod | (small ? 16ul : 0ul));
		foreach (world.Feature f in list) mixIn((f.id * 31 + f.def) ^ ((ulong)f.leaves << 56) ^ ((ulong)f.inSeason << 60));
		return sig;
	}

	void build(ulong key, List<world.Feature> list, int lod, bool small, ulong sig, DVec3 cam, Ranges rg) {
		if (chunks_.TryGetValue(key, out Chunk old)) old.go?.Destroy();
		var c = new Chunk { cx = (int)(uint)(key >> 32), cz = (int)(uint)key, signature = sig, lod = lod, seen = true };
		chunks_[key] = c;
		var corner = new DVec3(c.cx * kChunkM, 0, c.cz * kChunkM);
		c.go = new GameObject(root_, true, $"nature {c.cx},{c.cz}");
		place(c);
		if (lod == 0) {
			foreach (world.Feature f in list) {
				if (f.def >= lib_.features.Count) continue;
				world.FeatureDef def = lib_.defs().def(f.def);
				double dx = f.x - cam.x, dz = f.z - cam.z;
				float fd = (float)Math.Sqrt(dx * dx + dz * dz);
				if (def.height * f.scale < 1.0f && fd > rg.small) continue;
				int want = fd < rg.near ? 0 : 1;
				GameObject fo = null;
				foreach (nature.Model m in lib_.features[f.def]) {
					if (m.mesh < 0) continue;
					nature.Lods l = lib_.meshes[m.mesh];
					int k = l.has[want] ? want : l.has[0] ? 0 : l.has[1] ? 1 : -1;
					if (k < 0 || !nature.look(def, m, f, out compat.Color col)) continue;
					Model model = modelFor(m.mesh, k, col);
					if (model == null) continue;
					if (fo == null) {
						fo = new GameObject(c.go, true, def.id);
						fo.LocalPosition = Space.Local((float)(f.x - corner.x), (float)f.y, (float)(f.z - corner.z));
						fo.LocalRotation = Rotation.FromYaw(f.yaw * 180f / MathF.PI);
						fo.LocalScale = new Vector3(f.scale, f.scale, f.scale);
					}
					fo.AddComponent<ModelRenderer>().Model = model;
					c.triangles += l.cpu[k].pos.Count / 9;
				}
			}
			return;
		}
		world.MeshArrays merged = lib_.merge(list, corner, lod, !small);
		if (merged.empty()) return;
		c.go.AddComponent<ModelRenderer>().Model = Meshes.FromArrays(merged, Meshes.Ground);
		c.triangles = merged.triangles();
	}

	static void place(Chunk c) => c.go.WorldPosition = Space.ToWorld(c.cx * kChunkM, 0, c.cz * kChunkM);

	// One model file at one level of detail in one colour (times its shade), made the first time it's needed.
	Model modelFor(int mesh, int lod, compat.Color c) {
		uint rgba = c.r | (uint)c.g << 8 | (uint)c.b << 16 | (uint)c.a << 24;
		if (models_.TryGetValue((mesh, lod, rgba), out Model m)) return m;
		var a = new world.MeshArrays();
		nature.append(lib_.meshes[mesh].cpu[lod], new world.Feature(), new DVec3(0, 0, 0), c, a.pos, a.nrm, a.col);
		m = Meshes.FromArrays(a, Meshes.Ground);
		models_[(mesh, lod, rgba)] = m;
		return m;
	}

	// The workstations standing in the world (those aboard a vessel go with it); `aimed` is highlighted.
	public void updateStations(survival.SurvivalWorld w, uint aimed) {
		foreach (StationView s in stations_.Values) s.seen = false;
		foreach (survival.Station s in w.stations()) {
			if (s.vessel != 0 || s.def >= lib_.stations.Count) continue;
			bool hi = s.id == aimed;
			ulong sig = 0xcbf29ce484222325ul;
			void mixIn(ulong v) { sig ^= v; sig *= 0x100000001b3ul; }
			mixIn(s.def); mixIn((ulong)s.cell.x); mixIn((ulong)s.cell.y); mixIn((ulong)s.cell.z); mixIn((ulong)(s.rot & 3));
			mixIn(s.lit ? 1ul : 0ul); mixIn(hi ? 1ul : 0ul);
			if (stations_.TryGetValue(s.id, out StationView v)) {
				v.seen = true;
				if (v.signature == sig) continue;
				v.go?.Destroy();
			}
			v = new StationView { signature = sig, seen = true };
			stations_[s.id] = v;
			var lo = new world.CellPos(0, 0, 0);
			var hiCell = new world.CellPos(0, 0, 0);
			w.stationBox(s.def, s.cell, s.rot, ref lo, ref hiCell);
			v.base_ = new DVec3((lo.x + hiCell.x) * 0.5 * world.kCellM, lo.y * kPlateM, (lo.z + hiCell.z) * 0.5 * world.kCellM);
			v.go = new GameObject(root_, true, "station");
			v.go.WorldPosition = Space.ToWorld(v.base_);
			v.go.WorldRotation = Rotation.FromYaw((s.rot & 3) * 90f);
			addStationModels(v.go, lib_.stations[s.def], hi);
			if (s.lit) addStationModels(v.go, lib_.stationsLit[s.def], hi);
		}
		List<uint> gone = null;
		foreach (var (id, v) in stations_)
			if (!v.seen) (gone ??= new()).Add(id);
		if (gone != null)
			foreach (uint id in gone) { stations_[id].go?.Destroy(); stations_.Remove(id); }
	}

	void addStationModels(GameObject go, List<nature.Model> ms, bool highlight) {
		foreach (nature.Model m in ms) {
			if (m.mesh < 0) continue;
			nature.Lods l = lib_.meshes[m.mesh];
			int k = l.has[0] ? 0 : l.has[1] ? 1 : -1;
			if (k < 0) continue;
			compat.Color c = highlight ? nature.mix(m.color, new compat.Color(255, 255, 255, 255), 0.15f) : m.color;
			Model model = modelFor(m.mesh, k, c);
			if (model != null) go.AddComponent<ModelRenderer>().Model = model;
		}
	}

	public void clear() {
		foreach (Chunk c in chunks_.Values) c.go?.Destroy();
		chunks_.Clear();
		foreach (StationView s in stations_.Values) s.go?.Destroy();
		stations_.Clear();
	}
}
