// The C# side of tools/pbref.cpp: each mode prints what the C++ prints, for tools/compare_ref.sh to compare.
using PolyBrick;

static class Reference {
	static PartLibrary g_lib;

	static string hex(ulong h) => h.ToString("x16");

	static void coreFuzz(uint seed) {
		var s = new Scene(g_lib);
		var h = new History();
		var rng = new Mt19937(seed);
		int pick(int n) => (int)(rng.next() % (uint)n);
		for (int step = 0; step < 300; ++step) {
			List<PartInstance> parts = s.parts();
			int kind = parts.Count == 0 ? 0 : pick(10);
			var cmds = new List<Command>();
			if (kind < 5) {
				string id = g_lib.part((PartIndex)pick(g_lib.partCount())).id;
				long x = 10 * (pick(12) - 6);
				long z = 10 * (pick(12) - 6);
				Orientation rot = Orientation.yaw(pick(4));
				var color = (ColorIndex)pick(g_lib.colorCount());
				var p = new PartInstance(s.allocateId(), g_lib.findPart(id), 0, new IVec3(x, 0, z), rot, color, 0, 0);
				if (parts.Count != 0 && pick(2) != 0) {
					TickBox b = s.worldBounds(parts[pick(parts.Count)]);
					p.pos.x = b.min.x + 10 * pick(3);
					p.pos.z = b.min.z + 10 * pick(3);
					p.pos.y = b.max.y;
				}
				TickBox local = place(g_lib.part(p.def).bounds, p.rot, new IVec3(0, 0, 0));
				p.pos = p.pos - new IVec3(local.min.x, 0, local.min.z);
				cmds.Add(new PlaceParts(new[] { p }));
			} else if (kind < 7) {
				cmds.Add(new RemoveParts(new[] { parts[pick(parts.Count)].id }));
			} else if (kind < 9) {
				PartId id = parts[pick(parts.Count)].id;
				cmds.Add(new PaintParts(new[] { id }, new[] { (ColorIndex)pick(g_lib.colorCount()) }));
			} else {
				PartInstance m = parts[pick(parts.Count)];
				m.pos.x += 10 * (pick(3) - 1);
				m.pos.z += 10 * (pick(3) - 1);
				cmds.Add(new MoveParts(new[] { m }));
			}
			string err = "";
			bool ok = h.run(s, cmds, ref err);
			Console.Write(sprintf("%u %d %d %d %d %s %s\n", seed, step, ok ? 1 : 0, s.partCount(), s.connectionCount(), hex(s.stateHash()), err ?? ""));
		}
		var meta = new BlueprintMeta { name = "fuzz " + seed };
		Console.Write(writeBlueprint(blueprintFromScene(s, null, meta), g_lib));
		int undone = 0;
		while (h.undo(s)) ++undone;
		Console.Write(sprintf("undone %d %d %s\n", undone, s.partCount(), hex(s.stateHash())));
		int redone = 0;
		while (h.redo(s)) ++redone;
		Console.Write(sprintf("redone %d %d %s\n", redone, s.partCount(), hex(s.stateHash())));
	}

	static int core() {
		for (uint seed = 1; seed <= 12; ++seed) coreFuzz(seed);
		var s = new Scene(g_lib);
		var loose = new PlacementOptions { requireConnection = false };
		s.addPart(new PartInstance(1, g_lib.findPart("pb:brick_2x4"), 0, new IVec3(0, 0, 0)), loose);
		for (int i = 0; i < g_lib.partCount(); ++i)
			for (int o = 0; o < Orientation.kCount; ++o) {
				var p = new Placement((PartIndex)i, 0, new IVec3(0, 12, 0), Orientation.fromIndex(o));
				PlacementResult r = s.evaluate(p, loose);
				TickBox b = place(g_lib.part((PartIndex)i).bounds, p.rot, p.pos);
				Console.Write(sprintf("%s %d %d %d %d %s | %lld %lld %lld %lld %lld %lld\n", g_lib.part((PartIndex)i).id, o, r.valid ? 1 : 0,
				                      r.connections.Count, r.blockers.Count, r.reason, b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z));
			}
		return 0;
	}

	// ---- world ----

	static world.FeatureLibrary g_features;

	// Exact bits of a number, for comparing without rounding (BitConverter is fine here: this runs outside s&box).
	static ulong dbits(double v) => (ulong)BitConverter.DoubleToInt64Bits(v);
	static uint fbits(float v) => BitConverter.SingleToUInt32Bits(v);
	// FNV-1a over little-endian bytes.
	sealed class Fnv {
		public ulong h = 14695981039346656037ul;
		public void add(ulong v, int bytes) {
			for (int i = 0; i < bytes; ++i) {
				h ^= (v >> (8 * i)) & 0xff;
				h *= 1099511628211ul;
			}
		}
		public void addf(float v) => add(fbits(v), 4);
	}
	static void printf(string fmt, params object[] a) => Console.Write(sprintf(fmt, a));

	// A world's spawn, columns and climate at points near and far, rivers across the spawn, and features about it.
	static void worldGen(ulong seed, int version) {
		var s = new world.WorldSettings();
		s.seed = seed;
		s.generatorVersion = version;
		var g = new world.WorldGen(s, g_features);
		long sx = 0, sz = 0;
		g.findSpawn(ref sx, ref sz);
		printf("world %llu v%d spawn %lld %lld half %lld infinite %d\n", seed, version, sx, sz, g.halfCells(), g.infinite() ? 1 : 0);
		for (int k = 0; k < 40; ++k) {
			long dx = (k * 7919) % 2001 - 1000, dz = (k * 6271) % 2001 - 1000;
			long scale = k < 20 ? 3 : g.infinite() ? 40000 : 6;
			long x = sx + dx * scale, z = sz + dz * scale;
			double mx = ((double)x + 0.5) * world.kCellM, mz = ((double)z + 0.5) * world.kCellM;
			world.Column c = g.column(x, z);
			double e = g.elevationM(mx, mz, out double cont, out double mask, out double edge);
			double cold = g.coldness(mx, mz), @base = g.baseTemperature(mx, mz);
			world.WorldGen.Region r = g.region(mx, mz);
			double pe = g.plateEdge(mx, mz);
			world.WorldGen.River rv = g.river(mx, mz);
			world.TopoPatch tp = g.topoAt(mx, mz);
			printf("p %lld %lld | %d %d %d %d %d %x %x | %llx %llx %llx %llx | %llx %llx | %d %llx %lld %lld | %llx | %llx %llx %llx %llx %llx %llx | %s\n",
			       x, z, c.height, (int)c.surface, (int)c.sub, (int)c.subDepth, (int)c.biome,
			       fbits(c.temperature), fbits(c.moisture), dbits(e), dbits(cont), dbits(mask), dbits(edge), dbits(cold),
			       dbits(@base), (int)r.biome, dbits(r.edge), r.i, r.j, dbits(pe), dbits(rv.bank),
			       dbits(rv.width), dbits(rv.flowX), dbits(rv.flowZ), dbits(rv.delta), dbits(rv.deltaLevel),
			       tp != null ? tp.id : "-");
		}
		// Rivers: a line through the spawn, every 50 m for 30 km; the points within 300 m of a bank.
		if (version >= 5) {
			int near = 0;
			for (int k = -300; k < 300; ++k) {
				double mx = ((double)sx + 0.5) * world.kCellM + k * 50.0, mz = ((double)sz + 0.5) * world.kCellM + k * 17.0;
				world.WorldGen.River rv = g.river(mx, mz);
				if (rv.bank > 300) continue;
				++near;
				printf("r %d %llx %llx %llx %llx %llx %llx\n", k, dbits(rv.bank), dbits(rv.width), dbits(rv.flowX),
				       dbits(rv.flowZ), dbits(rv.delta), dbits(rv.deltaLevel));
			}
			printf("rivers %d\n", near);
		}
		// Features of the nine chunks about the spawn.
		long cx = floorDiv(sx, world.kChunkCells), cz = floorDiv(sz, world.kChunkCells);
		for (long j = -1; j <= 1; ++j)
			for (long i = -1; i <= 1; ++i) {
				var fs = new List<world.Feature>();
				g.features(cx + i, cz + j, fs);
				printf("f %lld %lld %zu\n", cx + i, cz + j, fs.Count);
				foreach (world.Feature f in fs)
					printf("  %llu %d %llx %llx %llx %x %x %d %x\n", f.id, (int)f.def, dbits(f.x),
					       dbits(f.y), dbits(f.z), fbits(f.yaw), fbits(f.scale), (int)f.biome, fbits(f.temperature));
			}
	}

	static void printMesh(string what, world.ChunkMesh m) {
		var h = new Fnv();
		foreach (float v in m.mesh.pos) h.addf(v);
		foreach (float v in m.mesh.nrm) h.addf(v);
		foreach (float v in m.mesh.uv) h.addf(v);
		foreach (byte v in m.mesh.col) h.add(v, 1);
		world.ChunkClimate c = m.climate;
		printf("%s lod %d tris %zu y %x %x hash %s climate %x %x %x %x %d %d\n", what, m.lod, m.triangles(),
		       fbits(m.minY), fbits(m.maxY), hex(h.h), fbits(c.tMin), fbits(c.tMax), fbits(c.swingMin), fbits(c.swingMax),
		       c.water ? 1 : 0, c.sea ? 1 : 0);
	}

	// Terrain about a world's spawn and its nearest water: meshes at each detail, with and without snow, after digging
	// and building; the surface, rays and studs; the water surface's samples and rings.
	static void terrainRef(ulong seed, int version) {
		var s = new world.WorldSettings();
		s.seed = seed;
		s.generatorVersion = version;
		var g = new world.WorldGen(s, g_features);
		var t = new world.Terrain(g);
		long sx = 0, sz = 0;
		g.findSpawn(ref sx, ref sz);
		// The nearest water east of the spawn (or the spawn itself, if none within 18 km).
		long wx = sx;
		for (long x = sx; x < sx + 60000; x += 7)
			if (g.column(x, sz).height <= world.kIceY) {
				wx = x;
				break;
			}
		printf("terrain %llu v%d spawn %lld %lld water %lld\n", seed, version, sx, sz, wx);
		foreach (long px in new[] { sx, wx }) {
			long cx = floorDiv(px, world.kChunkCells), cz = floorDiv(sz, world.kChunkCells);
			for (int lod = 0; lod <= 2; ++lod)
				foreach (double snow in new[] { -1.0, 0.8125, 0.3125 }) {
					var m = new world.ChunkMesh();
					world.meshChunk(t, cx, cz, lod, world.snapshotEdits(t, cx, cz), m, snow);
					printMesh(sprintf("mesh %lld %lld %g", cx, cz, snow), m);
					if (lod == 0 && snow > 0.8) printf("same %d %d %d\n", m.climate.sameSnow(0.3125, 0.30) ? 1 : 0,
					                                   m.climate.sameSnow(0.3125, 0.8125) ? 1 : 0, m.climate.sameSnow(-1, 0.3125) ? 1 : 0);
				}
		}
		// Dig a pit with a side tunnel, build a tower, cut a hole in the ice.
		long h = t.surfaceY(sx, sz);
		for (long y = h - 5; y < h; ++y) t.setCell(sx + 3, y, sz + 2, world.Mat.Air);
		t.setCell(sx + 4, h - 4, sz + 2, world.Mat.Air);
		for (long y = h; y < h + 6; ++y) t.setCell(sx - 2, y, sz - 1, y % 2 != 0 ? world.Mat.Stone : world.Mat.Clay);
		t.setIceYear(0.8125);
		t.setCell(wx, world.kIceY, sz, world.Mat.Air);
		foreach (long px in new[] { sx, wx }) {
			long cx = floorDiv(px, world.kChunkCells), cz = floorDiv(sz, world.kChunkCells);
			var m = new world.ChunkMesh();
			world.meshChunk(t, cx, cz, 0, world.snapshotEdits(t, cx, cz), m, 0.8125);
			printMesh("edited", m);
		}
		for (int k = -3; k <= 3; ++k) {
			long x = sx + k, z = sz + 2;
			printf("cell %lld surface %lld top %d water %d open %d frozen %d\n", x, t.surfaceY(x, z),
			       (int)t.cell(x, t.surfaceY(x, z) - 1, z), t.water(wx + k, -2, sz) ? 1 : 0, t.openWater(wx + k, -2, sz) ? 1 : 0,
			       t.frozenOver(wx + k, sz) ? 1 : 0);
		}
		// Rays from above and aslant, and studs about the spawn.
		for (int k = 0; k < 12; ++k) {
			var o = new DVec3((double)(sx * 10 + k * 7), (double)(h * 4 + 80 + k), (double)(sz * 10 - k * 3));
			double ax = (k % 4) * 0.3 - 0.45, az = (k % 3) * 0.25 - 0.25;
			double len = Math.Sqrt(ax * ax + 1 + az * az);
			var d = new DVec3(ax / len, -1 / len, az / len);
			double hitT = 0;
			Dir face = Dir.PosX;
			var cell = new world.CellPos();
			bool hit = t.raycastCell(o, d, 1e6, ref hitT, ref face, ref cell);
			printf("ray %d %d %llx %d %lld %lld %lld\n", k, hit ? 1 : 0, dbits(hitT), (int)face, cell.x, cell.y, cell.z);
		}
		int studs = 0;
		long sum = 0;
		var around = new TickBox(new IVec3(sx * 10 - 60, h * 4 - 40, sz * 10 - 60), new IVec3(sx * 10 + 60, h * 4 + 40, sz * 10 + 60));
		t.studsNear(around, p => {
			++studs;
			sum += p.x * 3 + p.y * 5 + p.z * 7;
		});
		printf("studs %d %lld intersects %d\n", studs, sum, t.intersects(around) ? 1 : 0);
		// The water surface about the water, without ice: samples and the first three rings.
		t.setIceYear(-1);
		for (long i = -6; i <= 6; ++i)
			for (long j = -6; j <= 6; ++j) t.chunk(floorDiv(wx, world.kChunkCells) + i, floorDiv(sz, world.kChunkCells) + j);
		var surf = new world.WaterSurface(t);
		double cxm = ((double)wx + 0.5) * world.kCellM, czm = ((double)sz + 0.5) * world.kCellM;
		int done = surf.update(cxm, czm, 40, 100000);
		printf("water update %d tiles %zu\n", done, surf.tiles());
		world.WaterSurface.anchorFor(cxm, czm, out long ai, out long aj);
		for (int l = 0; l < 3; ++l) {
			List<float> pos = new(), shore = new();
			var rgba = new List<byte>();
			surf.build(l, ai, aj, pos, rgba, shore);
			var hh = new Fnv();
			foreach (float v in pos) hh.addf(v);
			foreach (byte v in rgba) hh.add(v, 1);
			foreach (float v in shore) hh.addf(v);
			printf("water ring %d anchor %lld %lld verts %zu hash %s changed %d\n", l, ai, aj, pos.Count / 3, hex(hh.h), surf.takeChanged(l) ? 1 : 0);
		}
		for (int k = 0; k < 8; ++k) {
			world.WaterPoint p = world.waterPoint(t, cxm + k * 3.7 - 10, czm - k * 2.9 + 6);
			printf("wp %d %d %d %x %d %x %x %x\n", k, p.water ? 1 : 0, p.frozen ? 1 : 0, fbits(p.depthM), p.inland ? 1 : 0,
			       fbits(p.flowX), fbits(p.flowZ), fbits(p.scale));
		}
	}

	static void wavesRef(ulong seed) {
		var w = new world.Waves(seed);
		printf("waves %llu wind %x %x max %llx\n", seed, fbits(w.windX()), fbits(w.windZ()), dbits(w.maxAmplitude()));
		foreach (world.WaveTrain t in w.trains())
			printf("train %x %x %x %x %x %x\n", fbits(t.dirX), fbits(t.dirZ), fbits(t.k), fbits(t.omega), fbits(t.amp), fbits(t.phase0));
		foreach (world.WaveTrain t in w.ripples())
			printf("ripple %x %x %x %x %x %x\n", fbits(t.dirX), fbits(t.dirZ), fbits(t.k), fbits(t.omega), fbits(t.amp), fbits(t.phase0));
		for (int k = 0; k < 16; ++k) {
			double x = k * 1234.5 - 9000, z = -k * 777.25 + 3e5, tm = k * 3333.3;
			w.slope(x, z, tm, 0.8, out double dx, out double dz);
			printf("wave %d %llx %llx %llx %llx %x %x\n", k, dbits(w.seaState(tm)), dbits(w.height(x, z, tm, 0.8)), dbits(dx),
			       dbits(dz), fbits(w.phaseAt(k % 4, x, z, tm)), fbits(w.ripplePhaseAt(k % 4, x, z, tm)));
		}
	}

	static int worldMode() {
		string errors = "";
		g_features = new world.FeatureLibrary();
		if (!g_features.load("data/world/features.json", ref errors)) {
			Console.Write(errors);
			return 1;
		}
		foreach (ulong seed in new ulong[] { 1, 7, 42 })
			for (int version = 1; version <= 5; ++version) worldGen(seed, version);
		terrainRef(4, 5);
		terrainRef(7, 5);
		terrainRef(9, 4);
		terrainRef(3, 2);
		wavesRef(7);
		wavesRef(8);
		return 0;
	}

	public static int Run(string[] args) {
		string errors = "";
		g_lib = new PartLibrary();
		if (!g_lib.loadPack("data", ref errors)) {
			Console.Write(errors);
			return 1;
		}
		string mode = args.Length > 1 ? args[1] : "";
		if (mode == "core") return core();
		if (mode == "world") return worldMode();
		Console.Error.WriteLine("usage: ref core|world");
		return 2;
	}
}
