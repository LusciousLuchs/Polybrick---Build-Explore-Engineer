// The ground around the player, as s&box models: render/TerrainRenderer's planning, with the core's mesher
// (world.meshChunk) run here on the main thread within a few milliseconds a frame (the C++ game meshes on worker
// threads; the core here has no locks). Every chunk within the distance, at the detail its distance calls for: missing
// chunks first, then edited ones, then the day's snow, then detail changes; chunks well out of range are dropped.
// Colour is in the vertices (polybrick_vertex.shader).
using Sandbox;

namespace PolyBrick;

public sealed class TerrainView {
	static readonly double kChunkM = world.kChunkCells * world.kCellM;

	sealed class Chunk {
		public long cx, cz;
		public int lod;
		public uint version;
		public double snowYear = -1;
		public world.ChunkClimate climate = new();
		public GameObject go;      // null when the chunk has no faces
		public int triangles;
	}
	struct Job {
		public long cx, cz;
		public int lod;
		public uint version;
		public float priority;
		public bool missing;
	}

	readonly world.Terrain terrain_;
	readonly GameObject root_;
	readonly Dictionary<ulong, Chunk> chunks_ = new();
	readonly List<Job> want_ = new();
	double snowYear_ = -1;
	int placedFor_ = -1;

	public int Triangles { get; private set; }
	public int Count => chunks_.Count;
	public int Shown { get; private set; }
	public double MeshMs { get; private set; }   // the last frame's meshing time

	public TerrainView(world.Terrain terrain, GameObject root) {
		terrain_ = terrain;
		root_ = root;
	}

	public static int lodFor(float d) => d < 80 ? 0 : d < 170 ? 1 : 2;

	public void setSnowYear(double y) => snowYear_ = y;

	public bool readyAround(DVec3 p, int r) {
		long ccx = (long)Math.Floor(p.x / kChunkM), ccz = (long)Math.Floor(p.z / kChunkM);
		for (long dz = -r; dz <= r; ++dz)
			for (long dx = -r; dx <= r; ++dx)
				if (!chunks_.ContainsKey(world.chunkKey(ccx + dx, ccz + dz))) return false;
		return true;
	}

	// Plan and build within `budgetMs`; drop chunks out of range.
	public void update(DVec3 cam, float distance, double budgetMs) {
		long ccx = (long)Math.Floor(cam.x / kChunkM), ccz = (long)Math.Floor(cam.z / kChunkM);
		int R = (int)Math.Ceiling(distance / kChunkM) + 1;
		want_.Clear();
		for (long dz = -R; dz <= R; ++dz)
			for (long dx = -R; dx <= R; ++dx) {
				long cx = ccx + dx, cz = ccz + dz;
				double mx = (cx + 0.5) * kChunkM - cam.x, mz = (cz + 0.5) * kChunkM - cam.z;
				float d = (float)Math.Sqrt(mx * mx + mz * mz);
				if (d > distance + (float)kChunkM) continue;
				int lod = lodFor(d);
				uint ver = terrain_.chunkVersion(cx, cz);
				bool have = chunks_.TryGetValue(world.chunkKey(cx, cz), out Chunk c);
				bool snowOnly = false;
				if (have && c.lod == lod && c.version == ver) {
					if (c.snowYear == snowYear_) continue;
					// A new day: only chunks where the snow could have come or gone are built again.
					if (c.climate.sameSnow(c.snowYear, snowYear_)) { c.snowYear = snowYear_; continue; }
					snowOnly = true;
				}
				float pri = d + (!have ? 0f : c.version != ver ? 20f : snowOnly ? 250f : 400f);
				want_.Add(new Job { cx = cx, cz = cz, lod = lod, version = ver, priority = pri, missing = !have });
			}
		want_.Sort((a, b) => a.priority.CompareTo(b.priority));
		long t0 = System.Diagnostics.Stopwatch.GetTimestamp();
		double ms() => (System.Diagnostics.Stopwatch.GetTimestamp() - t0) * 1000.0 / System.Diagnostics.Stopwatch.Frequency;
		foreach (var j in want_) {
			build(j);
			if (ms() > budgetMs) break;
		}
		MeshMs = ms();

		// Forget chunks well out of range.
		double drop = distance + 3 * kChunkM;
		List<ulong> gone = null;
		foreach (var (key, c) in chunks_) {
			double mx = (c.cx + 0.5) * kChunkM - cam.x, mz = (c.cz + 0.5) * kChunkM - cam.z;
			if (mx * mx + mz * mz > drop * drop) (gone ??= new()).Add(key);
		}
		if (gone != null)
			foreach (ulong key in gone) { free(chunks_[key]); chunks_.Remove(key); }

		// Place everything again when the view's origin has moved.
		if (placedFor_ != Space.Moved) {
			placedFor_ = Space.Moved;
			foreach (var c in chunks_.Values) place(c);
		}
		int tris = 0, shown = 0;
		foreach (var c in chunks_.Values) { tris += c.triangles; if (c.go != null) shown++; }
		Triangles = tris;
		Shown = shown;
	}

	void build(Job j) {
		var m = new world.ChunkMesh();
		world.EditSnapshot edits = j.lod == 0 ? world.snapshotEdits(terrain_, j.cx, j.cz) : null;
		world.meshChunk(terrain_, j.cx, j.cz, j.lod, edits, m, snowYear_);
		ulong key = world.chunkKey(j.cx, j.cz);
		if (chunks_.TryGetValue(key, out Chunk old)) free(old);
		var c = new Chunk { cx = j.cx, cz = j.cz, lod = m.lod, version = j.version, snowYear = m.snowYear, climate = m.climate };
		if (!m.mesh.empty()) {
			c.go = new GameObject(root_, true, $"chunk {j.cx},{j.cz}");
			var r = c.go.AddComponent<ModelRenderer>();
			r.Model = Meshes.FromArrays(m.mesh, Meshes.Ground);
			c.triangles = m.mesh.triangles();
			place(c);
		}
		chunks_[key] = c;
	}

	static void place(Chunk c) {
		if (c.go != null) c.go.WorldPosition = Space.ToWorld(c.cx * kChunkM, 0, c.cz * kChunkM);
	}

	static void free(Chunk c) {
		c.go?.Destroy();
		c.go = null;
	}

	public void clear() {
		foreach (var c in chunks_.Values) free(c);
		chunks_.Clear();
	}
}
