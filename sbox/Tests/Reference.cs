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

	// ---- life ----

	static void addStr(Fnv h, string s) {
		byte[] b = System.Text.Encoding.UTF8.GetBytes(s);
		foreach (byte ch in b) h.add(ch, 1);
		h.add((ulong)b.Length, 4);
	}
	static void addD(Fnv h, double v) => h.add(dbits(v), 8);
	static void addV(Fnv h, DVec3 v) {
		addD(h, v.x);
		addD(h, v.y);
		addD(h, v.z);
	}
	static ulong bit(bool b) => b ? 1ul : 0ul;

	// Every field of an animal.
	static void addCreature(Fnv h, life.Creature c) {
		h.add(c.id, 4);
		h.add(c.species, 2);
		h.add(c.home, 8);
		h.add(c.group, 4);
		h.add(bit(c.leader), 1);
		h.add(bit(c.young), 1);
		addV(h, c.pos);
		foreach (float v in new[] { c.yaw, c.speed, c.scale, c.health, c.maxHealth }) h.addf(v);
		h.add((ulong)(int)c.mode, 1);
		foreach (float v in new[] { c.modeTime, c.think, c.hold }) h.addf(v);
		h.add(c.target, 4);
		addV(h, c.goal);
		foreach (float v in new[] { c.cooldown, c.windup, c.struck }) h.addf(v);
		h.add(c.strikes, 1);
		h.addf(c.anger);
		h.add(c.angerAt, 4);
		foreach (float v in new[] { c.hunger, c.gait, c.hurt, c.stunned, c.deadTime, c.warned, c.zig }) h.addf(v);
		h.add((uint)c.avoid, 4);
		h.add(c.rng, 8);
		foreach (bool b in new[] { c.tame, c.prowler, c.stay, c.lured }) h.add(bit(b), 1);
		h.add((uint)c.fed, 4);
		h.add((uint)c.feedsNeeded, 4);
		addStr(h, c.name);
		addV(h, c.stayAt);
		foreach (bool b in new[] { c.flying, c.perched, c.perchDest, c.swimming }) h.add(bit(b), 1);
		addV(h, c.dest);
		foreach (float v in new[] { c.vy, c.flap, c.glide }) h.addf(v);
		h.add((uint)c.eggs, 4);
		addD(h, c.laid);
		h.add((ulong)c.crowed, 8);
		h.add(bit(c.female), 1);
		foreach (float v in new[] { c.grow, c.adultScale }) h.addf(v);
		addD(h, c.milked);
		addD(h, c.shornAt);
		h.add(bit(c.shorn), 1);
	}

	static void printCreature(life.Ecosystem e, life.Creature c) {
		var h = new Fnv();
		addCreature(h, c);
		printf("c %u %s %s %llx %llx %llx %x %x %u %llx\n", c.id, e.species().def(c.species).id, life.modeName(c.mode),
		       dbits(c.pos.x), dbits(c.pos.y), dbits(c.pos.z), fbits(c.yaw), fbits(c.health), c.target, h.h);
	}

	static void printHit(string what, life.HitEvent x) {
		var h = new Fnv();
		addV(h, x.point);
		addV(h, x.dir);
		addV(h, x.knock);
		printf("%s %u %u %u %x %d %x %d %llx\n", what, x.attacker, x.victim, (uint)x.victimSpecies, fbits(x.damage),
		       (int)x.type, fbits(x.venom), x.killed ? 1 : 0, h.h);
	}

	// A test landscape: terraced hills, lakes, biomes in 120 m squares, a tree trunk in every 23 m square, berry bushes.
	sealed class Land : life.Habitat {
		readonly double amp;
		public Land(double a) { amp = a; }
		public override double groundY(double x, double z) {
			double h = amp * (Math.Sin(x * 0.031) + 0.8 * Math.Cos(z * 0.027)) + 0.3 * Math.Sin((x - z) * 0.11);
			return Math.Floor(h / 0.12) * 0.12;
		}
		public override bool water(double x, double z) => Math.Sin(x * 0.013) + Math.Cos(z * 0.017) > 1.25;
		public override double waterY(double x, double z) => groundY(x, z) + 0.4;
		static readonly world.Biome[] kB = {
			world.Biome.Grasslands, world.Biome.TemperateForest, world.Biome.Savannah, world.Biome.Taiga, world.Biome.Jungle,
			world.Biome.Desert, world.Biome.Swamp, world.Biome.Tundra, world.Biome.TropicalCoast, world.Biome.Mountains,
		};
		public override world.Biome biome(double x, double z) {
			long bx = (long)Math.Floor(x / 120), bz = (long)Math.Floor(z / 120);
			return kB[((bx * 7 + bz * 13) % 10 + 10) % 10];
		}
		static void trunk(long i, long j, out double cx, out double cz) {
			cx = i * 23.0 + 5 + (j % 3) * 4;
			cz = j * 23.0 + 7 + (i % 2) * 6;
		}
		public override bool blocked(DVec3 lo, DVec3 hi) {
			long i0 = (long)Math.Floor((lo.x - 22) / 23), i1 = (long)Math.Floor((hi.x + 4) / 23);
			long j0 = (long)Math.Floor((lo.z - 22) / 23), j1 = (long)Math.Floor((hi.z + 4) / 23);
			for (long i = i0; i <= i1; ++i)
				for (long j = j0; j <= j1; ++j) {
					trunk(i, j, out double cx, out double cz);
					double @base = groundY(cx, cz);
					if (lo.x < cx + 0.35 && cx - 0.35 < hi.x && lo.z < cz + 0.35 && cz - 0.35 < hi.z && lo.y < @base + 6 && @base < hi.y)
						return true;
				}
			return false;
		}
		bool nearestTrunk(DVec3 near, double radius, double up, ref DVec3 at) {
			double best = radius;
			bool found = false;
			long i0 = (long)Math.Floor((near.x - radius - 22) / 23), i1 = (long)Math.Floor((near.x + radius + 4) / 23);
			long j0 = (long)Math.Floor((near.z - radius - 22) / 23), j1 = (long)Math.Floor((near.z + radius + 4) / 23);
			for (long i = i0; i <= i1; ++i)
				for (long j = j0; j <= j1; ++j) {
					trunk(i, j, out double cx, out double cz);
					double d = G.hypot(cx - near.x, cz - near.z);
					if (d < best) {
						best = d;
						at = new DVec3(cx, groundY(cx, cz) + up, cz);
						found = true;
					}
				}
			return found;
		}
		public override bool findFood(Food f, DVec3 near, double radius, ref DVec3 at) {
			if (f == Food.TallTree) return nearestTrunk(near, radius, 0, ref at);
			double best = radius;
			bool found = false;
			long i0 = (long)Math.Floor((near.x - radius - 4) / 17), i1 = (long)Math.Floor((near.x + radius + 4) / 17);
			long j0 = (long)Math.Floor((near.z - radius - 12) / 17), j1 = (long)Math.Floor((near.z + radius + 4) / 17);
			for (long i = i0; i <= i1; ++i)
				for (long j = j0; j <= j1; ++j) {
					if (((i * 5 + j * 3) % 4 + 4) % 4 != 0) continue;
					double bx = i * 17.0 + 3, bz = j * 17.0 + 11;
					double d = G.hypot(bx - near.x, bz - near.z);
					if (d < best) {
						best = d;
						at = new DVec3(bx, groundY(bx, bz), bz);
						found = true;
					}
				}
			return found;
		}
		public override bool findPerch(DVec3 near, double radius, ref DVec3 at) => nearestTrunk(near, radius, 6, ref at);
	}

	static void printAll(life.Ecosystem e) {
		printf("creatures %zu tame %d\n", e.creatures().Count, e.tameCount());
		foreach (life.Creature c in e.creatures()) printCreature(e, c);
	}

	static ulong summary(life.Ecosystem e) {
		var h = new Fnv();
		foreach (life.Creature c in e.creatures()) addCreature(h, c);
		return h.h;
	}

	// The nearest living animal within `r` of p (the first in the list on a tie), or null. `tameable`: only wild ones that
	// can be tamed.
	static life.Creature nearest(life.Ecosystem e, DVec3 p, double r, bool tameToo, bool tameable = false) {
		life.Creature best = null;
		double bd = r;
		foreach (life.Creature c in e.creatures()) {
			if (!c.alive() || (c.tame && !tameToo)) continue;
			if (tameable && (c.tame || !e.species().def(c.species).tameable())) continue;
			double d = G.hypot(c.pos.x - p.x, c.pos.z - p.z);
			if (d < bd) {
				bd = d;
				best = c;
			}
		}
		return best;
	}

	// Sixteen kinds of animal, alone or in groups, in a ring round `at`.
	static void menagerie(life.Ecosystem e, life.SpeciesLibrary lib, Land land, DVec3 at) {
		string[] ids = { "pb:deer", "pb:wolf", "pb:bear", "pb:seagull", "pb:swan", "pb:wild_chicken", "pb:cow", "pb:sheep",
		                 "pb:elephant", "pb:lion", "pb:duck", "pb:giant_spider", "pb:goose", "pb:horse", "pb:giant_scorpion", "pb:boar" };
		int k = 0;
		foreach (string id in ids) {
			ushort s = lib.find(id);
			uint g = e.newGroup();
			int n = 1 + k % 3;
			for (int i = 0; i < n; ++i) {
				double a = k * 0.7 + i * 0.3, r = 10 + k * 1.5 + i;
				double x = at.x + Math.Sin(a) * r, z = at.z + Math.Cos(a) * r;
				uint c = e.spawn(s, new DVec3(x, land.water(x, z) ? land.waterY(x, z) : land.groundY(x, z), z), n > 1 ? g : 0,
				                 i == 0 && n > 1, i == 2);
				if (k == 5 || k == 6 || k == 7) e.makeTame(c, 100);  // the chickens, cows and sheep are someone's
			}
			++k;
		}
		printf("menagerie %zu\n", e.creatures().Count);
	}

	// One long run: the player walks over the land through days and nights and does things to the animals.
	static void lifeRun(life.SpeciesLibrary lib, ulong seed, double amp, float radius, int maxCreatures, float safe, bool sunGiven,
	                    int steps) {
		printf("run %llu %x %x %d %x %d\n", seed, fbits((float)amp), fbits(radius), maxCreatures, fbits(safe), sunGiven ? 1 : 0);
		var land = new Land(amp);
		var e = new life.Ecosystem(lib);
		e.setSeed(seed);
		e.spawnRadius = radius;
		e.despawnRadius = radius + 64;
		e.maxCreatures = maxCreatures;
		e.safeRadius = safe;
		e.safeCentre = new DVec3(10, 0, 5);
		e.healthScale = 1.25f;
		e.enemySpawnScale = 1.5f;
		var clk = new life.Clock();
		clk.daySeconds = 240;
		clk.time = 100;
		string[] held = { "", "pb:berries", "pb:raw_meat", "pb:wild_grain", "pb:bread" };
		const float dt = 0.05f;
		var o = new life.Observer();
		for (int step = 0; step < steps; ++step) {
			double t = step * (double)dt;
			clk.time += dt;
			if (step == steps / 2) clk.time += 0.4 * clk.daySeconds;  // slept
			double day = clk.time / clk.daySeconds;
			clk.timeOfDay = (float)(day % 1.0);
			clk.season = (byte)((int)day % 4);
			if (sunGiven) {
				clk.sunHeight = (float)(Math.Sin(2 * 3.14159265358979323846 * ((double)clk.timeOfDay - 0.25)) * 0.8 - 0.1);
				clk.sunNoon = 0.7f;
			}
			double px = 30 * Math.Sin(t * 0.02) + t * 0.5, pz = 25 * Math.Cos(t * 0.031);
			if (step >= steps / 3 && step < steps / 3 + 60) px += 5000;  // off far away, and back
			o.pos = new DVec3(px, land.groundY(px, pz), pz);
			o.present = step % 500 < 470;
			o.sprinting = t % 20.0 < 3;
			o.sneaking = t % 20.0 >= 10 && t % 20.0 < 13;
			o.held = held[(int)(t / 15) % 5];
			o.heldFood = o.held.Length != 0;
			if (step == 10 || step == steps * 2 / 3) menagerie(e, lib, land, o.pos);
			e.update(dt, land, o, clk);
			foreach (life.HitEvent x in e.takeHits()) printHit("hit", x);
			foreach (life.Notice n in e.takeNotices()) printf("notice %u %d %s\n", n.creature, n.always ? 1 : 0, n.text);
			foreach (uint th in e.takeThefts()) printf("theft %d %u\n", step, th);
			if (step % 70 == 35) {
				life.Creature c = nearest(e, o.pos, 120, false);
				if (c != null) {
					uint id = c.id;
					double dx = c.pos.x - o.pos.x, dz = c.pos.z - o.pos.z;
					double l = G.hypot(dx, dz);
					if (l > 1e-9) { dx /= l; dz /= l; }
					else { dx = 1; dz = 0; }
					bool ok = e.hit(id, 8.0f + (float)(step % 5) * 3, (life.DamageType)(step % 6), e.center(c), new DVec3(dx, 0, dz), clk);
					printf("strike %d %u %d\n", step, id, ok ? 1 : 0);
					foreach (life.HitEvent x in e.takeHits()) printHit("hit", x);
				}
			}
			if (step % 110 == 55) {
				life.Creature c = nearest(e, o.pos, 120, false);
				if (c != null) {
					printf("stagger %d %u\n", step, c.id);
					e.stagger(c.id, 1.5f);
				}
			}
			if (step % 50 == 20 && o.held.Length != 0) {
				life.Creature c = nearest(e, o.pos, 25, true);
				if (c != null) {
					uint id = c.id;
					life.FeedResult r = e.feed(id, o.held, o, clk, 0.7f);
					printf("feed %d %u %s %d %d %d\n", step, id, o.held, (int)r.what, r.fed, r.needed);
				}
			}
			if (step % 100 == 70) {
				life.Creature c = nearest(e, o.pos, 25, false, true);
				if (c != null) {
					uint id = c.id;
					string food = e.species().def(c.species).tameFoods[0];
					life.FeedResult r = e.feed(id, food, o, clk, 0.5f);
					printf("feed %d %u %s %d %d %d\n", step, id, food, (int)r.what, r.fed, r.needed);
				}
			}
			if (step % 400 == 200) printf("call %d %d\n", step, e.callTame(o.pos, 60));
			if (step % 300 == 150) e.disturb(o.pos, 18);
			if (step % 600 == 300) {  // three more animals tamed on the spot
				var ids = new List<uint>();
				foreach (life.Creature c in e.creatures())
					if (c.alive() && !c.tame && ids.Count < 3 && G.hypot(c.pos.x - o.pos.x, c.pos.z - o.pos.z) < 60) ids.Add(c.id);
				foreach (uint id in ids) {
					e.makeTame(id, clk.time);
					printf("tamed %d %u\n", step, id);
				}
			}
			if (step % 200 == 100) {
				int k = 0;
				IReadOnlyList<life.Creature> cs = e.creatures();
				for (int ci = 0; ci < cs.Count; ++ci) {
					life.Creature c = cs[ci];
					if (!c.tame) continue;
					uint id = c.id;
					int milk = e.milk(id, clk), wool = e.shear(id, clk), eggs = e.takeEggs(id);
					printf("farm %d %u %d %d %d\n", step, id, milk, wool, eggs);
					if (k == 0 && step % 400 == 100) {
						e.setStay(id, true);
						e.rename(id, "  Rex the  Great  ");
					}
					if (k == 1 && step % 800 == 500) e.release(id);
					++k;
				}
			}
			if (step % 40 == 0) {
				double a = t * 0.7;
				var d = new DVec3(Math.Cos(a), -0.1, Math.Sin(a));
				double l = Math.Sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
				d = new DVec3(d.x / l, d.y / l, d.z / l);
				uint id = 0;
				double tt = 0;
				bool hitAny = e.raycast(new DVec3(o.pos.x, o.pos.y + 1.6, o.pos.z), d, 30, step % 80 == 0, ref id, ref tt);
				printf("ray %d %d %u %llx\n", step, hitAny ? 1 : 0, id, dbits(tt));
			}
			if (step % 20 == 19) printf("t %d %zu %d %llx\n", step, e.creatures().Count, e.tameCount(), summary(e));
		}
		printAll(e);
		// Saved and loaded.
		var w = new json.Writer();
		e.write(w);
		printf("save %s\n", w.text());
		var doc = new json.Document();
		string err = "";
		if (!doc.parse(w.text(), "life", ref err)) printf("bad save %s\n", err);
		var e2 = new life.Ecosystem(lib);
		e2.setSeed(seed + 1);
		e2.read(doc.root(), ref err);
		printf("loaded %s\n", err);
		printAll(e2);
		for (int step = 0; step < 60; ++step) {
			clk.time += dt;
			e2.update(dt, land, o, clk);
			e2.takeHits();
			e2.takeNotices();
		}
		printf("after %zu %llx\n", e2.creatures().Count, summary(e2));
		// Forgotten (a new world) and filled again: the active regions' map keeps its buckets.
		e.clear();
		for (int step = 0; step < 60; ++step) {
			clk.time += dt;
			o.pos.x += 0.2;
			e.update(dt, land, o, clk);
			e.takeHits();
			e.takeNotices();
		}
		printf("cleared %zu %llx\n", e.creatures().Count, summary(e));
	}

	static int lifeMode() {
		var lib = new life.SpeciesLibrary();
		string errors = "";
		if (!lib.load("data/life/species.json", ref errors)) {
			Console.Write(errors);
			return 1;
		}
		foreach (life.SpeciesDef d in lib.defs()) {
			var h = new Fnv();
			foreach (float v in d.density) h.addf(v);
			foreach (float v in new[] { d.width, d.height, d.length, d.scaleMin, d.scaleMax, d.youngChance, d.health, d.walk, d.run,
			                            d.fly, d.cruise, d.turn, d.stepHeight, d.sight, d.hearing, d.personalSpace, d.attack.damage,
			                            d.attack.reach, d.attack.cooldown, d.attack.windup, d.attack.venom, d.attack.knock,
			                            d.attack.toss, d.hungerHours, d.butcherSeconds, d.regrowDays, d.growDays, d.milk.days,
			                            d.wool.days })
				h.addf(v);
			foreach (ushort s in d.prey) h.add(s, 2);
			h.add(0xffff, 2);
			foreach (ushort s in d.fears) h.add(s, 2);
			foreach (life.SpeciesDrop x in d.drops) {
				addStr(h, x.item);
				h.add((uint)x.min, 4);
				h.add((uint)x.max, 4);
			}
			foreach (string f in d.tameFoods) addStr(h, f);
			for (int i = 0; i < 3; ++i) {
				h.add(d.blood[i], 1);
				h.add(d.color[i], 1);
			}
			printf("species %s|%s|%s|%x %d %d %d %d %d %d %d %d %d %d %d|%s|%s|%s %d|%s %d|%llx\n", d.id, d.name, d.model, d.traits,
			       (int)d.temperament, (int)d.schedule, (int)d.diet, (int)d.attack.type, (int)d.attack.style, (int)d.kind,
			       d.groupMin, d.groupMax, d.tameMin, d.tameMax, d.bleeds ? 1 : 0, d.warning, d.lays, d.milk.item, d.milk.count,
			       d.wool.item, d.wool.count, h.h);
		}
		lifeRun(lib, 42, 1.5, 112, 140, 0, false, 3600);
		lifeRun(lib, 7, 4.0, 400, 600, 50, true, 2400);
		lifeRun(lib, 1234567, 0.2, 200, 300, 0, false, 2400);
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
		if (mode == "life") return lifeMode();
		Console.Error.WriteLine("usage: ref core|world|life");
		return 2;
	}
}
