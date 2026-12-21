// tests/world_tests.cpp: world generation and terrain (src/world). Run from the repository root.
using PolyBrick;
using static PolyBrick.world;

static partial class WorldTests {
	static PartLibrary g_lib = new PartLibrary();
	static FeatureLibrary g_features = new FeatureLibrary();

	static void printf(string fmt, params object[] a) => Console.Write(sprintf(fmt, a));

	public static void Run() {
		string errors = "";
		g_lib = new PartLibrary();
		g_features = new FeatureLibrary();
		if (!g_lib.loadPack("data", ref errors) || !g_features.load("data/world/features.json", ref errors)) {
			printf("can't load data: %s\n", errors);
			CHECK(false);
			return;
		}
		testFeatureData();
		testDeterminism();
		testBiomesAndShape();
		testInfinite();
		testContinents();
		testSeaways();
		testWaves();
		testWater();
		testFeatures();
		testLoading();
		testTerrainCells();
		testTerrainAsGround();
		testBuildingOnTerrain();
		testMesher();
		testRealHills();
		testClimate();
	}

	static void testFeatureData() {
		CHECK(g_features.defs().Count >= 10);
		CHECK(g_features.find("tree_broadleaf") >= 0);
		CHECK(g_features.find("copper_vein") >= 0);
		CHECK(g_features.find("tin_vein") >= 0);
		// A grid cell can hold one feature: every biome's densities must leave room for empty ground.
		for (int b = 0; b < kBiomeCount; ++b) {
			double sum = 0;
			foreach (FeatureDef d in g_features.defs()) sum += d.density[b];
			CHECK(sum < 20.0);
		}
		// Unknown biome names are reported.
		string errors = "";
		var bad = new FeatureLibrary();
		string path = "build/bad_features.json";
		if (G.files.write(path, "{\"features\": [{\"id\": \"x\", \"density\": {\"forrest\": 1}}]}")) {
			CHECK(!bad.load(path, ref errors));
			CHECK(errors.Contains("forrest"));
			G.files.remove(path);
		}
	}

	static void testDeterminism() {
		var s = new WorldSettings();
		s.seed = 12345;
		WorldGen a = new WorldGen(s, g_features), b = new WorldGen(s, g_features);
		s.seed = 54321;
		var c = new WorldGen(s, g_features);
		int differ = 0;
		for (long z = -3000; z <= 3000; z += 377)
			for (long x = -3000; x <= 3000; x += 411) {
				Column ca = a.column(x, z), cb = b.column(x, z), cc = c.column(x, z);
				CHECK(ca.height == cb.height && ca.surface == cb.surface && ca.biome == cb.biome);
				if (ca.height != cc.height) ++differ;
			}
		CHECK(differ > 100);  // another seed is another world
		List<Feature> fa = new(), fb = new();
		long sx = 0, sz = 0;
		a.findSpawn(ref sx, ref sz);
		a.features(floorDiv(sx, kChunkCells), floorDiv(sz, kChunkCells), fa);
		b.features(floorDiv(sx, kChunkCells), floorDiv(sz, kChunkCells), fb);
		CHECK(fa.Count == fb.Count);
		for (int i = 0; i < fa.Count && i < fb.Count; ++i)
			CHECK(fa[i].id == fb[i].id && fa[i].def == fb[i].def && fa[i].x == fb[i].x && fa[i].scale == fb[i].scale);
	}

	static void testBiomesAndShape() {
		// Across a few seeds, a finite 4 km world (generator version 2) has land and sea, ocean at its edges, and a spread
		// of biomes.
		var seen = new HashSet<int>();
		foreach (ulong seed in new ulong[] { 1, 2, 3, 77 }) {
			var s = new WorldSettings();
			s.seed = seed;
			s.generatorVersion = 2;
			var g = new WorldGen(s, g_features);
			CHECK(!g.infinite() && g.halfCells() == (long)(2000 / kCellM));
			long half = g.halfCells();
			int land = 0, total = 0, highest = -1000, lowest = 1000;
			for (long z = -half; z <= half; z += 97)
				for (long x = -half; x <= half; x += 97) {
					Column c0 = g.column(x, z);
					seen.Add((int)c0.biome);
					++total;
					if (c0.height > 0) ++land;
					highest = Math.Max(highest, c0.height);
					lowest = Math.Min(lowest, c0.height);
				}
			double landFrac = (double)land / total;
			printf("seed %llu: land %.0f%%, heights %d..%d plates\n", seed, landFrac * 100, lowest, highest);
			CHECK(landFrac > 0.2 && landFrac < 0.9);
			CHECK(highest > 150);  // some hills or mountains (18 m)
			CHECK(lowest < -50);   // real ocean depth
			// The rim is ocean.
			CHECK(g.column(half, 0).biome == Biome.Ocean);
			CHECK(g.column(0, -half).biome == Biome.Ocean);
			CHECK(g.column(-half, half).height < 0);
			// Spawn is on dry, gentle land in a mild biome.
			long sx = 0, sz = 0;
			g.findSpawn(ref sx, ref sz);
			Column c = g.column(sx, sz);
			CHECK(c.height > 0);
			CHECK(c.biome != Biome.Ocean && c.biome != Biome.Arctic && c.biome != Biome.Volcanic);
		}
		printf("%zu of %d biomes seen\n", seen.Count, kBiomeCount);
		CHECK(seen.Count >= 9);
		CHECK(seen.Contains((int)Biome.Ocean));
	}

	// Infinite worlds (generator version 3, 0.15.0's new worlds): no ocean ring, broad warm and cold regions instead of
	// latitude, land a thousand km out as good as at the middle, and a start in whatever biome the seed gives.
	static void testInfinite() {
		var seen = new HashSet<int>();
		int land = 0, total = 0, hot = 0, cold = 0;
		foreach (ulong seed in new ulong[] { 1, 2, 3, 77 }) {
			var s = new WorldSettings();
			s.seed = seed;
			s.generatorVersion = 3;
			var g = new WorldGen(s, g_features);
			CHECK(g.infinite());
			CHECK(g.halfCells() * kCellM > 4.9e7);  // the far border, 50,000 km out: 100,000 km across
			// A 24 km square, every 120 m.
			int highest = -1000, lowest = 1000;
			for (long z = -40000; z <= 40000; z += 400)
				for (long x = -40000; x <= 40000; x += 400) {
					Column c = g.column(x, z);
					seen.Add((int)c.biome);
					++total;
					highest = Math.Max(highest, c.height);
					lowest = Math.Min(lowest, c.height);
					if (c.height <= 0) continue;
					++land;
					double t = g.baseTemperature((x + 0.5) * kCellM, (z + 0.5) * kCellM);
					hot += t > 21 ? 1 : 0;
					cold += t < 0 ? 1 : 0;
				}
			CHECK(highest > 150 && lowest < -50);
			// Coldness comes out even from 0 to 1, like latitude did.
			var q = new int[4];
			for (int i = 0; i < 2000; ++i) {
				double c = g.coldness(i * 7919.0 - 5e6, i * 6271.0 + 3e6);
				CHECK(c >= 0 && c <= 1);
				++q[Math.Min(3, (int)(c * 4))];
			}
			for (int k = 0; k < 4; ++k) CHECK(q[k] > 300 && q[k] < 700);
			// The edge of the old world is just more world: no ring of ocean at 2 km, 8 km or 32 km.
			int farLand = 0;
			foreach (double km in new[] { 2.0, 8.0, 32.0 })
				for (int a = 0; a < 64; ++a) {
					double ang = a * 6.283185307179586 / 64;
					farLand += g.column((long)(Math.Cos(ang) * km * 1000 / kCellM), (long)(Math.Sin(ang) * km * 1000 / kCellM)).height > 0 ? 1 : 0;
				}
			CHECK(farLand > 192 / 4);
			// A thousand km out: land and sea, hills, features, the same as anywhere.
			{
				long far = (long)(1.0e6 / kCellM);
				int fl = 0, fh = -1000, fn = 0;
				var fb = new HashSet<int>();
				for (long z = far; z < far + 20000; z += 400)
					for (long x = -far; x < -far + 20000; x += 400) {
						Column c = g.column(x, z);
						fl += c.height > 0 ? 1 : 0;
						fh = Math.Max(fh, c.height);
						fb.Add((int)c.biome);
						++fn;
					}
				var fs = new List<Feature>();
				for (int i = 0; i < 40 && fs.Count == 0; ++i) g.features(floorDiv(-far, kChunkCells) + i * 7, floorDiv(far, kChunkCells) + i * 3, fs);
				printf("  seed %llu, 1000 km out: land %.0f%%, highest %.1f m, %zu biomes, features %zu\n",
				       seed, 100.0 * fl / fn, fh * kPlateM, fb.Count, fs.Count);
				CHECK(fl > fn / 5 && fl < fn && fh > 80 && fb.Count >= 4 && fs.Count != 0);
			}
		}
		{
			double landFrac = (double)land / total;
			printf("  infinite: land %.0f%%, of it %.0f%% hot and %.0f%% below freezing; %zu biomes\n", landFrac * 100,
			       100.0 * hot / land, 100.0 * cold / land, seen.Count);
			CHECK(landFrac > 0.4 && landFrac < 0.9);
			CHECK(hot > land / 8 && hot < land / 2);
			CHECK(cold > land / 10 && cold < land * 2 / 5);
			CHECK(seen.Count >= 12);
		}

		// Spawn: dry, gentle land in any biome, different from seed to seed, the same for one seed.
		var spawnBiomes = new HashSet<int>();
		for (ulong seed = 1; seed <= 30; ++seed) {
			var s = new WorldSettings();
			s.seed = seed;
			s.generatorVersion = 3;
			WorldGen g = new WorldGen(s, g_features), again = new WorldGen(s, g_features);
			long x = 0, z = 0, x2 = 0, z2 = 0;
			g.findSpawn(ref x, ref z);
			again.findSpawn(ref x2, ref z2);
			CHECK(x == x2 && z == z2);
			Column c = g.column(x, z);
			CHECK(c.height >= 12 && c.biome != Biome.Ocean);
			for (int d = -3; d <= 3; d += 3)
				for (int e = -3; e <= 3; e += 3) CHECK(Math.Abs(g.column(x + d, z + e).height - c.height) <= 2);
			CHECK(llabs(x) * kCellM <= 12001 && llabs(z) * kCellM <= 12001);
			spawnBiomes.Add((int)c.biome);
		}
		printf("  spawns over 30 seeds land in %zu biomes\n", spawnBiomes.Count);
		CHECK(spawnBiomes.Count >= 5);
	}

	// Patches of one value on a grid (8-connected), as cell counts. Cells `skip` names are in none; patches touching the
	// grid's edge are left out, and so are those touching a skipped cell if `skipSpoils`.
	static List<int> patches(int n, Func<int, int, bool> same, Func<int, bool> skip, bool skipSpoils) {
		var seen = new bool[n * n];
		var sizes = new List<int>();
		var stack = new List<int>();
		for (int k = 0; k < n * n; ++k) {
			if (seen[k] || skip(k)) continue;
			int count = 0;
			bool whole = true;
			seen[k] = true;
			stack.Clear();
			stack.Add(k);
			while (stack.Count != 0) {
				int q = stack[stack.Count - 1];
				stack.RemoveAt(stack.Count - 1);
				++count;
				int qi = q % n, qj = q / n;
				if (qi == 0 || qj == 0 || qi == n - 1 || qj == n - 1) whole = false;
				for (int dj = -1; dj <= 1; ++dj)
					for (int di = -1; di <= 1; ++di) {
						int ni = qi + di, nj = qj + dj, nk = nj * n + ni;
						if ((di == 0 && dj == 0) || ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
						if (skip(nk)) whole = whole && !skipSpoils;
						else if (!seen[nk] && same(q, nk)) {
							seen[nk] = true;
							stack.Add(nk);
						}
					}
			}
			if (whole) sizes.Add(count);
		}
		sizes.Sort();
		return sizes;
	}

	// Generator version 4's continents (worlds made with 0.15.1).
	static void testContinents() {
		foreach (ulong seed in new ulong[] { 1, 7 }) {
			var s = new WorldSettings();
			s.generatorVersion = 4;
			s.seed = seed;
			var g = new WorldGen(s, g_features);
			CHECK(g.infinite());
			CHECK(g.halfCells() * kCellM > 4.9e7);  // 100,000 km across

			// Continents: over a 1200 km square, every 6 km, the land comes in a few big masses with sea between them, not
			// one web of land or a scatter of islands.
			{
				const int N = 200;
				const double step = 6000;
				const int cellKm2 = 36;
				var land = new bool[N * N];
				int landCount = 0;
				for (int j = 0; j < N; ++j)
					for (int i = 0; i < N; ++i) {
						g.elevationM((i - N / 2) * step, (j - N / 2) * step, out double c, out _);
						land[j * N + i] = c > 0;
						landCount += c > 0 ? 1 : 0;
					}
				List<int> masses = patches(N, (_, _) => true, k => !land[k], false);
				int big = 0;  // landmasses of 5000 km2 and more, whole in the square
				foreach (int m in masses) big += m * cellKm2 >= 5000 ? 1 : 0;
				// The largest landmass, counting those cut by the edge of the square.
				int largest = 0;
				{
					var seen = new bool[N * N];
					for (int k = 0; k < N * N; ++k) {
						if (seen[k] || !land[k]) continue;
						int count = 0;
						var st = new List<int> { k };
						seen[k] = true;
						while (st.Count != 0) {
							int q = st[st.Count - 1];
							st.RemoveAt(st.Count - 1);
							++count;
							int qi = q % N, qj = q / N;
							int[][] nb = { new[] { qi - 1, qj }, new[] { qi + 1, qj }, new[] { qi, qj - 1 }, new[] { qi, qj + 1 } };
							foreach (int[] p in nb)
								if (p[0] >= 0 && p[1] >= 0 && p[0] < N && p[1] < N && land[p[1] * N + p[0]] && !seen[p[1] * N + p[0]]) {
									seen[p[1] * N + p[0]] = true;
									st.Add(p[1] * N + p[0]);
								}
						}
						largest = Math.Max(largest, count);
					}
				}
				printf("  seed %llu, 1200 km square: land %.0f%%, %d whole landmasses over 5000 km2 (of %zu), largest %d km2\n",
				       seed, 100.0 * landCount / (N * N), big, masses.Count, largest * cellKm2);
				CHECK(landCount > N * N * 3 / 10 && landCount < N * N * 6 / 10);
				CHECK(big >= 3);                                   // separate continents
				CHECK(largest * cellKm2 >= 40000);                 // one of them at least 200 km across
				CHECK(largest < landCount * 7 / 10);               // not all one landmass
			}

			// Biome regions: around the start, a 20 km square every 50 m. Away from the sea, every patch of one biome is a
			// region or more (no scraps under a quarter of a square km), and a typical one is a couple of km across.
			long sx = 0, sz = 0;
			g.findSpawn(ref sx, ref sz);
			{
				const int N = 400;
				long step = (long)(50 / kCellM);
				var bio = new byte[N * N];
				var height = new int[N * N];
				for (int j = 0; j < N; ++j)
					for (int i = 0; i < N; ++i) {
						long x = sx + (i - N / 2) * step, z = sz + (j - N / 2) * step;
						Column c = g.column(x, z);
						bio[j * N + i] = (byte)c.biome;
						height[j * N + i] = c.height;
						if (c.biome != Biome.Ocean && (i * 7 + j * 3) % 97 == 0)
							CHECK(g.region(((double)x + 0.5) * kCellM, ((double)z + 0.5) * kCellM).biome == c.biome);
					}
				bool sea(int k) => bio[k] == (byte)Biome.Ocean;
				List<int> sizes = patches(N, (a, b) => bio[a] == bio[b], sea, true);
				const double km2 = 0.05 * 0.05;
				CHECK(sizes.Count >= 8);
				if (sizes.Count != 0) {
					printf("  seed %llu: %zu inland biome patches around the start, smallest %.2f km2, median %.2f km2\n",
					       seed, sizes.Count, sizes[0] * km2, sizes[sizes.Count / 2] * km2);
					CHECK(sizes[0] * km2 >= 0.25);
					CHECK(sizes[sizes.Count / 2] * km2 >= 1.0 && sizes[sizes.Count / 2] * km2 <= 15.0);
				}
				// Where two biomes meet, the ground goes on without a step: find the very cells either side of the border.
				int borders = 0, worst = 0;
				for (int j = 0; j < N && borders < 300; j += 3)
					for (int i = 0; i + 1 < N && borders < 300; ++i) {
						byte a = bio[j * N + i], b = bio[j * N + i + 1];
						if (a == b || sea(j * N + i) || sea(j * N + i + 1)) continue;
						long lo = sx + (i - N / 2) * step, hi = lo + step;
						long z = sz + (j - N / 2) * step;
						while (hi - lo > 1) {
							long mid = (lo + hi) / 2;
							if ((byte)g.column(mid, z).biome == a) lo = mid;
							else hi = mid;
						}
						Column l = g.column(lo, z), r = g.column(hi, z);
						if (l.height <= 0 || r.height <= 0) continue;
						worst = Math.Max(worst, Math.Abs(l.height - r.height));
						++borders;
					}
				printf("  seed %llu: %d biome borders crossed, biggest step %d plates\n", seed, borders, worst);
				CHECK(borders >= 20);
				CHECK(worst <= 4);
			}

			// A thousand km out, and near the far border: continents and seas, hills and features, as anywhere.
			foreach (double km in new[] { 1000.0, 49000.0 }) {
				long far = (long)(km * 1000 / kCellM);
				int fl = 0, fn = 0, fh = -1000;
				var fb = new HashSet<int>();
				long lx = 0, lz = 0;
				for (long z = far; z < far + 1300000; z += 26000)  // a 400 km square, every 8 km
					for (long x = -far; x < -far + 1300000; x += 26000) {
						Column c = g.column(x, z);
						++fn;
						fb.Add((int)c.biome);
						if (c.height <= 0) continue;
						++fl;
						fh = Math.Max(fh, c.height);
						if (c.height > 12) {
							lx = x;
							lz = z;
						}
					}
				var fs = new List<Feature>();
				for (int i = -6; i <= 6 && fs.Count == 0; ++i) g.features(floorDiv(lx, kChunkCells) + i, floorDiv(lz, kChunkCells), fs);
				printf("  seed %llu, %.0f km out: land %.0f%%, highest %.1f m, %zu biomes, %zu features by the land\n",
				       seed, km, 100.0 * fl / fn, fh * kPlateM, fb.Count, fs.Count);
				CHECK(fl > fn / 10 && fl < fn && fh * kPlateM > 30 && fb.Count >= 5 && fs.Count != 0);
			}
		}

		// Climate: over a 200 km square, about as much hot and cold land as before, and every biome somewhere.
		{
			var seen = new HashSet<int>();
			int land = 0, hot = 0, cold = 0;
			foreach (ulong seed in new ulong[] { 2, 3 }) {
				var s = new WorldSettings();
				s.generatorVersion = 4;
				s.seed = seed;
				var g = new WorldGen(s, g_features);
				for (long z = -330000; z <= 330000; z += 6600)  // every 2 km
					for (long x = -330000; x <= 330000; x += 6600) {
						Column c = g.column(x, z);
						seen.Add((int)c.biome);
						if (c.height <= 0) continue;
						++land;
						hot += c.temperature > 21 ? 1 : 0;
						cold += c.temperature < 0 ? 1 : 0;
					}
			}
			printf("  continents: of the land %.0f%% hot and %.0f%% below freezing; %zu biomes\n", 100.0 * hot / land,
			       100.0 * cold / land, seen.Count);
			CHECK(hot > land / 8 && hot < land / 2);
			CHECK(cold > land / 10 && cold < land * 2 / 5);
			CHECK(seen.Count == kBiomeCount);
		}

		// More or less land, as the world's setting asks.
		{
			var share = new double[2];
			for (int k = 0; k < 2; ++k) {
				var s = new WorldSettings();
				s.generatorVersion = 4;
				s.seed = 5;
				s.landAmount = k != 0 ? 0.9f : 0.1f;
				var g = new WorldGen(s, g_features);
				int land = 0, n = 0;
				for (int j = 0; j < 120; ++j)
					for (int i = 0; i < 120; ++i) {
						g.elevationM((i - 60) * 5000.0, (j - 60) * 5000.0, out double c, out _);
						land += c > 0 ? 1 : 0;
						++n;
					}
				share[k] = (double)land / n;
			}
			printf("  land setting 0.1: %.0f%% land, 0.9: %.0f%%\n", share[0] * 100, share[1] * 100);
			CHECK(share[0] < 0.3 && share[1] > 0.6);
		}

		// The start: dry, gentle land in any biome, the same for one seed; on a continent even when the middle is sea.
		var spawnBiomes = new HashSet<int>();
		for (ulong seed = 1; seed <= 30; ++seed) {
			var s = new WorldSettings();
			s.generatorVersion = 4;
			s.seed = seed;
			WorldGen g = new WorldGen(s, g_features), again = new WorldGen(s, g_features);
			long x = 0, z = 0, x2 = 0, z2 = 0;
			g.findSpawn(ref x, ref z);
			again.findSpawn(ref x2, ref z2);
			CHECK(x == x2 && z == z2);
			Column c = g.column(x, z);
			CHECK(c.height >= 12 && c.biome != Biome.Ocean);
			for (int d = -3; d <= 3; d += 3)
				for (int e = -3; e <= 3; e += 3) CHECK(Math.Abs(g.column(x + d, z + e).height - c.height) <= 2);
			spawnBiomes.Add((int)c.biome);
		}
		printf("  starts over 30 seeds land in %zu biomes\n", spawnBiomes.Count);
		CHECK(spawnBiomes.Count >= 5);
	}
}

static partial class WorldTests {
	// Generator version 5: continents with open sea between them, rivers to the sea, deltas.
	static void testSeaways() {
		CHECK(kGeneratorVersion == 5);
		foreach (ulong seed in new ulong[] { 1, 7 }) {
			var s = new WorldSettings();
			s.seed = seed;
			var g = new WorldGen(s, g_features);
			CHECK(g.settings().generatorVersion == 5 && g.infinite());

			// Over a 2400 km square, every 12 km: continents and islands of many sizes, with sea between them, and the sea
			// all one (every landmass can be sailed round, and to from anywhere).
			const int N = 200;
			const double step = 12000;
			const int cellKm2 = 144;
			var land = new bool[N * N];
			int landCount = 0;
			for (int j = 0; j < N; ++j)
				for (int i = 0; i < N; ++i) {
					g.elevationM((i - N / 2) * step, (j - N / 2) * step, out double c0, out _);
					land[j * N + i] = c0 > 0;
					landCount += c0 > 0 ? 1 : 0;
				}
			List<int> masses = patches(N, (_, _) => true, k => !land[k], false);
			int big = 0;
			foreach (int m in masses) big += m * cellKm2 >= 5000 ? 1 : 0;
			int largest = masses.Count == 0 ? 0 : masses[masses.Count - 1];
			// The open sea: flooded from the square's edge.
			var open = new bool[N * N];
			{
				var st = new List<int>();
				for (int k = 0; k < N; ++k)
					foreach (int e in new[] { k, (N - 1) * N + k, k * N, k * N + N - 1 })
						if (!land[e] && !open[e]) {
							open[e] = true;
							st.Add(e);
						}
				while (st.Count != 0) {
					int q = st[st.Count - 1];
					st.RemoveAt(st.Count - 1);
					int qi = q % N, qj = q / N;
					int[][] nb = { new[] { qi - 1, qj }, new[] { qi + 1, qj }, new[] { qi, qj - 1 }, new[] { qi, qj + 1 } };
					foreach (int[] p in nb) {
						if (p[0] < 0 || p[1] < 0 || p[0] >= N || p[1] >= N) continue;
						int r = p[1] * N + p[0];
						if (!land[r] && !open[r]) {
							open[r] = true;
							st.Add(r);
						}
					}
				}
			}
			// Every landmass of any size touches the open sea.
			int landlocked = 0, checkedN = 0;
			{
				var seen = new bool[N * N];
				for (int k = 0; k < N * N; ++k) {
					if (seen[k] || !land[k]) continue;
					bool coast = false;
					int count = 0;
					var st = new List<int> { k };
					seen[k] = true;
					while (st.Count != 0) {
						int q = st[st.Count - 1];
						st.RemoveAt(st.Count - 1);
						++count;
						int qi = q % N, qj = q / N;
						for (int dj = -1; dj <= 1; ++dj)
							for (int di = -1; di <= 1; ++di) {
								int ni = qi + di, nj = qj + dj;
								if (ni < 0 || nj < 0 || ni >= N || nj >= N) continue;
								int r = nj * N + ni;
								if (open[r] && (di == 0 || dj == 0)) coast = true;
								if (land[r] && !seen[r]) {
									seen[r] = true;
									st.Add(r);
								}
							}
					}
					if (count * cellKm2 >= 5000) {
						++checkedN;
						landlocked += !coast ? 1 : 0;
					}
				}
			}
			printf("  seed %llu, 2400 km square: land %.0f%%, %d whole landmasses over 5000 km2, largest %d km2; %d of %d " +
			       "big landmasses on the open sea\n",
			       seed, 100.0 * landCount / (N * N), big, largest * cellKm2, checkedN - landlocked, checkedN);
			CHECK(landCount > N * N / 5 && landCount < N * N * 45 / 100);
			CHECK(big >= 12);
			CHECK(largest * cellKm2 >= 60000 && largest < landCount * 3 / 10);
			CHECK(landlocked == 0);

			// Where two continents come close, a strait parts them: wherever the land field says "between two continents",
			// it is open water a boat can sail.
			int straits = 0;
			for (int k = 0; k < 4000 && straits < 40; ++k) {
				double x = (fmod(k * 7919.0, 2400.0) - 1200.0) * 1000.0, z = (fmod(k * 6271.0, 2400.0) - 1200.0) * 1000.0;
				if (g.plateEdge(x, z) > -1000) continue;
				++straits;
				Column c = g.column((long)floor(x / kCellM), (long)floor(z / kCellM));
				CHECK(c.height <= -10);  // more than a metre of water
			}
			printf("  seed %llu: %d points in straits, all open water\n", seed, straits);
			CHECK(straits >= 5);

			// Rivers: around the start, follow some downstream; each stays water a boat could float on (sea level, not dry)
			// all the way to the sea.
			long sx = 0, sz = 0;
			g.findSpawn(ref sx, ref sz);
			int followed = 0, deltas = 0, lakes = 0;
			var starts = new List<(double, double)>();
			for (int k = 0; k < 4000 && followed < 6; ++k) {
				double x = sx * kCellM + (fmod(k * 7919.0, 300.0) - 150.0) * 1000.0;
				double z = sz * kCellM + (fmod(k * 6271.0, 300.0) - 150.0) * 1000.0;
				WorldGen.River r = g.river(x, z);
				if (r.width < 12 || r.bank > 2000) continue;
				// Step onto the river: across the bank, towards the water.
				for (int t = 0; t < 400 && r.bank > -0.3 * r.width; ++t) {
					double best0 = r.bank, bx0 = x, bz0 = z;
					for (int a = 0; a < 8; ++a) {
						double ang = a * 0.7853981633974483, d = max(5.0, min(200.0, r.bank * 0.5 + 5));
						WorldGen.River q = g.river(x + cos(ang) * d, z + sin(ang) * d);
						if (q.bank < best0) {
							best0 = q.bank;
							bx0 = x + cos(ang) * d;
							bz0 = z + sin(ang) * d;
						}
					}
					if (bx0 == x && bz0 == z) break;
					x = bx0;
					z = bz0;
					r = g.river(x, z);
				}
				if (r.bank > -0.3 * r.width) continue;
				{
					g.elevationM(x, z, out double c0, out _);
					if (c0 < 0.05) continue;  // inland: a couple of km from the sea and more
					bool again = false;
					foreach (var (px0, pz0) in starts) again = again || hypot(px0 - x, pz0 - z) < 3000;
					if (again) continue;
					starts.Add((x, z));
				}
				++followed;
				double x0 = x, z0 = z;
				bool reached = false, dry = false, lake = false;
				double travelled = 0, maxDelta = 0, widest = r.width;
				while (travelled < 600000) {
					double stepM = max(4.0, 0.25 * r.width);
					double nx = x + r.flowX * stepM, nz = z + r.flowZ * stepM;
					// Keep to the middle: of a few points across the stream, the one deepest in it.
					double px = -r.flowZ, pz = r.flowX;
					double best = 1e9, bx = nx, bz = nz;
					for (int a = -3; a <= 3; ++a) {
						double ox = nx + px * a * 0.12 * r.width, oz = nz + pz * a * 0.12 * r.width;
						double b = g.river(ox, oz).bank;
						if (b < best) {
							best = b;
							bx = ox;
							bz = oz;
						}
					}
					x = bx;
					z = bz;
					travelled += stepM;
					double e = g.elevationM(x, z, out double c, out _);
					r = g.river(x, z);
					widest = max(widest, r.width);
					maxDelta = max(maxDelta, r.delta);
					Column col = g.column((long)floor(x / kCellM), (long)floor(z / kCellM));
					if (col.height >= 0) {
						dry = true;
						printf("  seed %llu: dry at %.0f, %.0f m (river %.0f m wide, bank %.1f)\n", seed, x, z, r.width, r.bank);
						break;
					}
					if (c < 0 && e < -1.5 && col.height <= -8 && r.delta < 0.5) {  // out at sea, a metre deep and more
						reached = true;
						break;
					}
					if (r.flowX == 0 && r.flowZ == 0 && r.bank < 0) {  // a lake in a hollow, the river's end
						lake = true;
						break;
					}
				}
				printf("  seed %llu: a river from %.0f, %.0f m followed %.1f km to %s, widening to %.0f m%s\n",
				       seed, x0, z0, travelled / 1000, reached ? "the sea" : lake ? "a lake" : "nowhere", widest,
				       maxDelta > 0.5 ? ", through a delta" : "");
				CHECK((reached || lake) && !dry);
				lakes += lake ? 1 : 0;
				deltas += maxDelta > 0.5 ? 1 : 0;
			}
			CHECK(followed >= 4);
			CHECK(deltas >= 1);
			CHECK(lakes <= 1);  // a few end in lakes; most reach the sea

			// The start: dry, gentle land.
			Column cs = g.column(sx, sz);
			CHECK(cs.height >= 12 && cs.biome != Biome.Ocean);
			CHECK(g.river(sx * kCellM, sz * kCellM).bank > 0);
		}

		// Climate over a 1000 km square of land: hot and cold places, but they don't sit side by side; every biome
		// somewhere.
		{
			var seen = new HashSet<int>();
			int land = 0, hot = 0, cold = 0, clash = 0;
			foreach (ulong seed in new ulong[] { 2, 3 }) {
				var s = new WorldSettings();
				s.seed = seed;
				var g = new WorldGen(s, g_features);
				for (long z = -1660000; z <= 1660000; z += 33000)  // every 10 km
					for (long x = -1660000; x <= 1660000; x += 33000) {
						Column c = g.column(x, z);
						seen.Add((int)c.biome);
						if (c.height <= 0) continue;
						++land;
						hot += c.temperature > 21 ? 1 : 0;
						cold += c.temperature < 0 ? 1 : 0;
						// Ten km on: never desert to ice.
						Column n = g.column(x + 33000, z);
						if (n.height > 0 && ((c.biome == Biome.Desert && n.biome == Biome.Arctic) ||
						                     (c.biome == Biome.Arctic && n.biome == Biome.Desert)))
							++clash;
					}
			}
			printf("  seaways: of the land %.0f%% hot and %.0f%% below freezing; %zu biomes; %d desert-to-ice neighbours\n",
			       100.0 * hot / land, 100.0 * cold / land, seen.Count, clash);
			CHECK(hot > land / 8 && hot < land / 2);
			CHECK(cold > land / 10 && cold < land * 2 / 5);
			CHECK(seen.Count == kBiomeCount);
			CHECK(clash == 0);
		}

		// More or less land, as the world's setting asks.
		{
			var share = new double[2];
			for (int k = 0; k < 2; ++k) {
				var s = new WorldSettings();
				s.seed = 5;
				s.landAmount = k != 0 ? 0.9f : 0.1f;
				var g = new WorldGen(s, g_features);
				int land = 0, n = 0;
				for (int j = 0; j < 120; ++j)
					for (int i = 0; i < 120; ++i) {
						g.elevationM((i - 60) * 20000.0, (j - 60) * 20000.0, out double c, out _);
						land += c > 0 ? 1 : 0;
						++n;
					}
				share[k] = (double)land / n;
			}
			printf("  seaways: land setting 0.1: %.0f%% land, 0.9: %.0f%%\n", share[0] * 100, share[1] * 100);
			CHECK(share[0] < 0.2 && share[1] > 0.4);
		}

		// Starts over many seeds: dry, gentle land in many biomes.
		var spawnBiomes = new HashSet<int>();
		for (ulong seed = 1; seed <= 30; ++seed) {
			var s = new WorldSettings();
			s.seed = seed;
			var g = new WorldGen(s, g_features);
			long x = 0, z = 0;
			g.findSpawn(ref x, ref z);
			Column c = g.column(x, z);
			CHECK(c.height >= 12 && c.biome != Biome.Ocean);
			for (int d = -3; d <= 3; d += 3)
				for (int e = -3; e <= 3; e += 3) CHECK(Math.Abs(g.column(x + d, z + e).height - c.height) <= 2);
			spawnBiomes.Add((int)c.biome);
		}
		printf("  seaways: starts over 30 seeds land in %zu biomes\n", spawnBiomes.Count);
		CHECK(spawnBiomes.Count >= 5);
	}
}

static partial class WorldTests {
	static void testFeatures() {
		var s = new WorldSettings();
		s.seed = 9;
		var g = new WorldGen(s, g_features);
		long sx = 0, sz = 0;
		g.findSpawn(ref sx, ref sz);
		// A patch of world around spawn has things to gather, all standing on dry ground.
		var fs = new List<Feature>();
		long cx = floorDiv(sx, kChunkCells), cz = floorDiv(sz, kChunkCells);
		for (long i = -3; i <= 3; ++i)
			for (long k = -3; k <= 3; ++k) g.features(cx + i, cz + k, fs);
		printf("%zu features near spawn\n", fs.Count);
		CHECK(fs.Count > 50);
		var ids = new HashSet<ulong>();
		foreach (Feature f in fs) {
			ids.Add(f.id);
			FeatureDef d = g_features.def(f.def);
			Column c = g.column((long)floor(f.x / kCellM), (long)floor(f.z / kCellM));
			CHECK(d.onWater || c.height > 0);
			CHECK(Math.Abs(f.y - Math.Max(c.height, 0) * kPlateM) < 1e-9);
			CHECK(f.scale >= d.scaleMin && f.scale <= d.scaleMax);
			CHECK(f.biome == c.biome && f.temperature == c.temperature);  // its climate travels with it
		}
		CHECK(ids.Count == fs.Count);  // ids are unique
		// Abundance: no vegetation leaves only minerals.
		s.vegetation = 0;
		var bare = new WorldGen(s, g_features);
		var fb = new List<Feature>();
		for (long i = -3; i <= 3; ++i)
			for (long k = -3; k <= 3; ++k) bare.features(cx + i, cz + k, fb);
		foreach (Feature f in fb) CHECK(g_features.def(f.def).mineral);
	}

	// Reading the ground without making chunks (0.16.2): a column from an unmade chunk comes from the generator and
	// leaves nothing cached, and the noise's gradient cache never changes a number, whatever it holds and on any thread.
	static void testLoading() {
		var s = new WorldSettings();
		s.seed = 7;
		var g = new WorldGen(s, g_features);
		var t = new Terrain(g);
		long sx = 0, sz = 0;
		g.findSpawn(ref sx, ref sz);
		static bool same(Column a, Column b) =>
			a.height == b.height && a.surface == b.surface && a.sub == b.sub && a.subDepth == b.subDepth &&
			a.biome == b.biome && a.temperature == b.temperature && a.moisture == b.moisture;
		bool allSame = true;
		for (int i = 0; i < 64; ++i) allSame = allSame && same(t.column(sx + i * 37, sz - i * 11), g.column(sx + i * 37, sz - i * 11));
		CHECK(allSame);
		CHECK(t.cachedChunks() == 0);  // nothing made
		long cx = floorDiv(sx, kChunkCells), cz = floorDiv(sz, kChunkCells);
		CHECK(t.cachedChunk(cx, cz) == null);
		t.chunk(cx, cz);
		CHECK(t.cachedChunk(cx, cz) != null && t.cachedChunks() == 1);
		allSame = true;
		for (int i = 0; i < kChunkCells; ++i)
			allSame = allSame && same(t.column(cx * kChunkCells + i, cz * kChunkCells + (i * 7) % kChunkCells),
			                          g.column(cx * kChunkCells + i, cz * kChunkCells + (i * 7) % kChunkCells));
		CHECK(allSame);

		// Noise: the same values with the cache cold, warm, churned, and on other threads.
		var pts = new List<double>();
		for (int i = 0; i < 2000; ++i) pts.Add(noise.fbm(7, 4242, i * 0.731, -i * 0.377, 5));
		for (int i = 0; i < 200000; ++i) noise.gradient(7, 99, i * 0.61, i * 1.37);  // push everything out
		bool stable = true;
		for (int i = 0; i < 2000; ++i) stable = stable && pts[i] == noise.fbm(7, 4242, i * 0.731, -i * 0.377, 5);
		CHECK(stable);
		var other = new double[pts.Count];
		var th = new System.Threading.Thread(() => {
			for (int i = 0; i < 2000; ++i) other[i] = noise.fbm(7, 4242, i * 0.731, -i * 0.377, 5);
		});
		th.Start();
		th.Join();
		CHECK(other.SequenceEqual(pts));
		// Exactly the formula without a cache, at a lattice corner's neighbourhood.
		double x = 12.25, z = -3.5;
		double fx = floor(x), fz = floor(z), dx = x - fx, dz = z - fz;
		static double grad(long gx, long gz, double px, double pz) {
			double a = noise.unit(noise.hash(1, 2, gx, gz)) * 6.283185307179586;
			return cos(a) * px + sin(a) * pz;
		}
		long ix = (long)fx, iz = (long)fz;
		double n00 = grad(ix, iz, dx, dz), n10 = grad(ix + 1, iz, dx - 1, dz);
		double n01 = grad(ix, iz + 1, dx, dz - 1), n11 = grad(ix + 1, iz + 1, dx - 1, dz - 1);
		double u = noise.fade(dx), v = noise.fade(dz);
		double a0 = n00 + (n10 - n00) * u, b0 = n01 + (n11 - n01) * u;
		CHECK(noise.gradient(1, 2, x, z) == (a0 + (b0 - a0) * v) * 1.41421356);
		CHECK(noise.gradient(1, 2, x, z) == (a0 + (b0 - a0) * v) * 1.41421356);  // and again, from the cache
	}

	static void testTerrainCells() {
		// Cell keys survive negative coordinates, and with their chunk's key they work anywhere in a 100,000 km world.
		foreach (CellPos cp in new[] { new CellPos(0, 0, 0), new CellPos(-1, -1, -1), new CellPos(123456, -300, -654321), new CellPos(-8000000, 32000, 7),
		                               new CellPos(166666666, 40, -166666666), new CellPos(-166666667, -2000, 9000001), new CellPos(8388608, 0, -8388609) })
			CHECK(cellFromKey(chunkKey(floorDiv(cp.x, kChunkCells), floorDiv(cp.z, kChunkCells)), cellKey(cp.x, cp.y, cp.z)) == cp);

		var s = new WorldSettings();
		s.seed = 4;
		var g = new WorldGen(s, g_features);
		var t = new Terrain(g);
		long x = 0, z = 0;
		g.findSpawn(ref x, ref z);
		Column c = g.column(x, z);
		CHECK(t.column(x, z).height == c.height);
		CHECK(t.surfaceY(x, z) == c.height);
		CHECK(t.solid(x, c.height - 1, z) && !t.solid(x, c.height, z));
		CHECK(t.cell(x, c.height - 1, z) == c.surface);
		CHECK(t.cell(x, c.height - 40, z) == Mat.Stone);

		// Dig the top two cells, then place one back.
		long ccx = floorDiv(x, kChunkCells), ccz = floorDiv(z, kChunkCells);
		uint v0 = t.chunkVersion(ccx, ccz);
		t.setCell(x, c.height - 1, z, Mat.Air);
		t.setCell(x, c.height - 2, z, Mat.Air);
		CHECK(t.surfaceY(x, z) == c.height - 2);
		CHECK(t.chunkVersion(ccx, ccz) > v0);
		t.setCell(x, c.height + 3, z, Mat.Stone);  // a floating block placed by the player
		CHECK(t.surfaceY(x, z) == c.height + 4);
		t.setCell(x, c.height + 3, z, Mat.Air);
		CHECK(t.surfaceY(x, z) == c.height - 2);
		// Putting the generated material back removes the edit.
		t.setCell(x, c.height - 1, z, c.surface);
		t.setCell(x, c.height - 2, z, c.materialAt(c.height - 2));
		CHECK(t.chunkEdits(ccx, ccz).Count == 0);
		CHECK(t.surfaceY(x, z) == c.height);
		// An edit at a chunk's edge also changes its neighbour (it shows that cell's side).
		long ex = ccx * kChunkCells;
		uint nv = t.chunkVersion(ccx - 1, ccz);
		t.setCell(ex, t.column(ex, z).height - 1, z, Mat.Air);
		CHECK(t.chunkVersion(ccx - 1, ccz) > nv);
	}

	static void testTerrainAsGround() {
		var s = new WorldSettings();
		s.seed = 4;
		var g = new WorldGen(s, g_features);
		var t = new Terrain(g);
		long x = 0, z = 0;
		g.findSpawn(ref x, ref z);
		long h = t.surfaceY(x, z);
		var stud = new IVec3(x * 10 + 5, h * 4, z * 10 + 5);
		CHECK(t.studAt(stud));
		CHECK(!t.studAt(stud + new IVec3(0, 4, 0)));
		CHECK(!t.studAt(stud + new IVec3(1, 0, 0)));
		// A box resting on the top is clear; one plate lower, it is inside the ground.
		var on = new TickBox(new IVec3(x * 10, h * 4, z * 10), new IVec3(x * 10 + 10, h * 4 + 12, z * 10 + 10));
		CHECK(!t.intersects(on));
		CHECK(t.intersects(new TickBox(on.min - new IVec3(0, 4, 0), on.max - new IVec3(0, 4, 0))));
		// studsNear finds the stud under a box sitting on it.
		int found = 0;
		t.studsNear(on, p => found += p == stud ? 1 : 0);
		CHECK(found == 1);

		// Looking straight down from above, the ray hits the top of the column.
		double hitT = 0;
		Dir face = Dir.NegY;
		var cell = new CellPos();
		var o = new DVec3((double)(x * 10 + 5), (double)(h * 4 + 100), (double)(z * 10 + 5));
		CHECK(t.raycastCell(o, new DVec3(0, -1, 0), 1e6, ref hitT, ref face, ref cell));
		CHECK(face == Dir.PosY);
		CHECK(Math.Abs(hitT - 100) < 1e-6);
		CHECK(cell == new CellPos(x, h - 1, z));
		// A slanted ray lands on a surface: open just before the hit, solid just after.
		var d = new DVec3(0.6, -0.5, 0.62);
		double len = sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
		var dn = new DVec3(d.x / len, d.y / len, d.z / len);
		var o2 = new DVec3((double)(x * 10), (double)(h * 4 + 60), (double)(z * 10));
		bool hitSlant = t.raycast(o2, dn, 1e6, ref hitT, ref face);
		CHECK(hitSlant);
		if (hitSlant) {
			bool solidAt(double tt) {
				var p = new DVec3(o2.x + dn.x * tt, o2.y + dn.y * tt, o2.z + dn.z * tt);
				return t.solid(floorDiv((long)floor(p.x), 10), floorDiv((long)floor(p.y), 4), floorDiv((long)floor(p.z), 10));
			}
			CHECK(!solidAt(hitT - 0.01));
			CHECK(solidAt(hitT + 0.01));
		}
	}

	static void testBuildingOnTerrain() {
		var s = new WorldSettings();
		s.seed = 4;
		var g = new WorldGen(s, g_features);
		var t = new Terrain(g);
		var scene = new Scene(g_lib);
		scene.setGround(t);
		long x = 0, z = 0;
		g.findSpawn(ref x, ref z);
		long h = t.surfaceY(x, z);

		// Point at the ground at spawn and place a 2x4 brick: it lands on the terrain's studs.
		var grp = new HeldGroup();
		grp.parts.Add(new PartInstance(0, g_lib.findPart("pb:brick_2x4"), 0, new IVec3(0, 0, 0), default, 0, 0, 0));
		grp.normalize(g_lib);
		var hit = new RayHit();
		hit.part = kGround;
		hit.face = Dir.PosY;
		hit.point = new DVec3((double)(x * 10 + 5), (double)(h * 4), (double)(z * 10 + 5));
		PlacementTry tr = findPlacement(scene, grp, hit, new PlacerOptions());
		CHECK(tr.valid);
		if (tr.valid) {
			foreach (PartInstance p0 in placedParts(grp, tr.offset)) {
				PartInstance p = p0;
				p.id = scene.allocateId();
				CHECK(scene.addPart(p, new PlacementOptions()));
				// It rests on the ground near spawn (the terrain may step under its footprint).
				CHECK(llabs(p.pos.y - h * 4) <= 12);
			}
		}
		// A brick sunk into the ground is refused.
		var sunk = new PartInstance(scene.allocateId(), g_lib.findPart("pb:brick_1x1"), 0, new IVec3(x * 10 + 40, h * 4 - 8, z * 10 + 40), default, 0, 0, 0);
		CHECK(!scene.addPart(sunk, new PlacementOptions()));
		// The scene's raycast sees the terrain.
		var rh = new RayHit();
		CHECK(scene.raycast(new DVec3((double)(x * 10 + 5), (double)(h * 4 + 400), (double)(z * 10 + 5)), new DVec3(0, -1, 0), ref rh));
		CHECK(rh.point.y >= (double)(h * 4) - 1e-6);
	}

	// Area of upward faces in a mesh list, in square metres.
	static double upArea(MeshArrays m) {
		double a = 0;
		for (int i = 0; i + 8 < m.pos.Count; i += 9) {
			if (m.nrm[i + 1] < 0.5f) continue;
			double ax = m.pos[i + 3] - m.pos[i], az = m.pos[i + 5] - m.pos[i + 2];
			double bx = m.pos[i + 6] - m.pos[i], bz = m.pos[i + 8] - m.pos[i + 2];
			a += Math.Abs(ax * bz - az * bx) * 0.5;
		}
		return a;
	}

	static void testMesher() {
		var s = new WorldSettings();
		s.seed = 4;
		var g = new WorldGen(s, g_features);
		var t = new Terrain(g);
		long x = 0, z = 0;
		g.findSpawn(ref x, ref z);
		long cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
		double chunkArea = (double)(kChunkCells * kChunkCells) * kCellM * kCellM;
		for (int lod = 0; lod <= 2; ++lod) {
			var m = new ChunkMesh();
			meshChunk(t, cx, cz, lod, snapshotEdits(t, cx, cz), m);
			// The tops cover the chunk exactly once (no overhangs here).
			CHECK(Math.Abs(upArea(m.mesh) - chunkArea) < 1e-3);
			// Every vertex has a colour.
			CHECK(m.mesh.col.Count == m.mesh.pos.Count / 3 * 4);
			CHECK(m.triangles() > 0);
			// Winding faces outward: the cross product of each triangle agrees with its normal.
			bool wound = true;
			{
				MeshArrays a = m.mesh;
				for (int i = 0; i + 8 < a.pos.Count; i += 9) {
					float ux = a.pos[i + 3] - a.pos[i], uy = a.pos[i + 4] - a.pos[i + 1], uz = a.pos[i + 5] - a.pos[i + 2];
					float vx = a.pos[i + 6] - a.pos[i], vy = a.pos[i + 7] - a.pos[i + 1], vz = a.pos[i + 8] - a.pos[i + 2];
					float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
					if (nx * a.nrm[i] + ny * a.nrm[i + 1] + nz * a.nrm[i + 2] <= 0) wound = false;
				}
			}
			CHECK(wound);
			printf("lod %d: %zu triangles\n", lod, m.triangles());
		}
		// Dig a pit and tunnel under the surface: the tops still cover the chunk, and the pit shows walls.
		var before = new ChunkMesh();
		meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), before);
		long mx = cx * kChunkCells + 10, mz = cz * kChunkCells + 10;
		long h = t.surfaceY(mx, mz);
		for (long y = h - 4; y < h; ++y) t.setCell(mx, y, mz, Mat.Air);
		t.setCell(mx + 1, h - 3, mz, Mat.Air);  // a side tunnel: leaves an overhang
		var after = new ChunkMesh();
		meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), after);
		static int sides(MeshArrays a) {
			int n = 0;
			for (int i = 1; i < a.nrm.Count; i += 9) n += Math.Abs(a.nrm[i]) < 0.5f ? 1 : 0;
			return n;
		}
		int sidesBefore = sides(before.mesh), sidesAfter = sides(after.mesh);
		CHECK(sidesAfter > sidesBefore);
		// The overhang adds one extra top (the tunnel floor) under the column above it.
		CHECK(Math.Abs(upArea(after.mesh) - (chunkArea + kCellM * kCellM)) < 1e-3);
	}
}

static partial class WorldTests {
	// Real-world hills (generator version 2): the patches load, new worlds use them, old worlds don't change.
	static void testRealHills() {
		TopoLibrary topo = g_features.topo();
		CHECK(topo.patches().Count >= 12);
		for (int f = 0; f < kTopoFamilies; ++f) CHECK(topo.family((TopoFamily)f).Count != 0);
		foreach (TopoPatch p in topo.patches()) {
			CHECK(p.size == 256 && p.h.Length == 256 * 256);
			CHECK(p.highM > p.lowM);
			double a = p.sample(10.3, 200.7);
			CHECK(a >= 0 && a <= 1);
		}
		// Land relief over a square of a 4 km world: v2 is hillier; "Hills 0" flattens it again.
		static double relief(int version, float hills, out double meanOut) {
			var s = new WorldSettings();
			s.seed = 7;
			s.generatorVersion = version;
			s.hills = hills;
			var g = new WorldGen(s, g_features);
			// Mean height, and how much the ground rises or falls from one sample to the next, 12 m on (land only).
			double sum = 0, rise = 0;
			int n = 0;
			for (int i = -60; i <= 60; ++i)
				for (int j = -60; j <= 60; ++j) {
					Column c = g.column((long)(i * 40), (long)(j * 40));  // every 12 m over 1.45 km
					Column e = g.column((long)(i * 40 + 40), (long)(j * 40));
					if (c.height <= 0 || e.height <= 0) continue;
					sum += c.height * kPlateM;
					rise += Math.Abs(e.height - c.height) * kPlateM;
					++n;
				}
			meanOut = sum / Math.Max(1, n);
			return rise / Math.Max(1, n);
		}
		double r1 = relief(1, 1, out double m1), r2 = relief(2, 1, out double m2), flat = relief(2, 0, out _);
		printf("  rise per 12 m: v1 %.2f m (mean height %.1f), v2 %.2f m (mean %.1f), v2 with no hills %.2f m\n", r1, m1, r2, m2, flat);
		CHECK(r2 > r1 * 1.2);
		CHECK(m2 > m1 + 3);
		CHECK(flat < r2 * 0.8);
		// The same answer every time, from any thread's cache.
		{
			var s = new WorldSettings();
			s.seed = 99;
			WorldGen a = new WorldGen(s, g_features), b = new WorldGen(s, g_features);
			bool same = true;
			for (int i = 0; i < 400; ++i) same &= a.column(i * 97 - 2000, i * 61 - 9000).height == b.column(i * 97 - 2000, i * 61 - 9000).height;
			CHECK(same);
			CHECK(a.topoAt(300, 200) == b.topoAt(300, 200));
		}
		// Version 1 worlds keep exactly their terrain: no patches in their sums.
		{
			var s1 = new WorldSettings();
			s1.seed = 7;
			s1.generatorVersion = 1;
			var none = new FeatureLibrary();  // no topo folder
			WorldGen withTopo = new WorldGen(s1, g_features), without = new WorldGen(s1, none);
			bool same = true;
			for (int i = 0; i < 400; ++i) same &= withTopo.column(i * 31, -i * 17).height == without.column(i * 31, -i * 17).height;
			CHECK(same);
			CHECK(withTopo.topoAt(0, 0) == null);
		}
	}

	// Seasons by biome, where snow lies, how leaves change, and snow on meshed tops.
	static void testClimate() {
		CHECK(Math.Abs(seasonCurve(0.3125) - 1) < 1e-5f && Math.Abs(seasonCurve(0.8125) + 1) < 1e-5f);
		CHECK(seasonCurve(0.0) < 0 && seasonCurve(0.5) > 0);
		CHECK(seasonalSwing(Biome.Taiga) > seasonalSwing(Biome.TemperateForest));
		CHECK(seasonalSwing(Biome.TemperateForest) > seasonalSwing(Biome.Savannah));
		CHECK(tropical(Biome.Jungle) && tropical(Biome.TropicalCoast) && !tropical(Biome.Savannah) && !tropical(Biome.Taiga));
		// The savannah's dry season browns its grass however warm it is.
		CHECK(leafStage(Foliage.Withers, Biome.Savannah, 26, 3) == LeafStage.Bare);
		CHECK(leafStage(Foliage.Withers, Biome.Savannah, 26, 1) == LeafStage.Green);
		var taiga = new Column();
		taiga.biome = Biome.Taiga;
		taiga.temperature = 3;
		taiga.height = 40;
		CHECK(snowChance(taiga, 0.8125) == 1 && snowChance(taiga, 0.3125) == 0);
		CHECK(snowy(5, 9, taiga, 0.8125) && !snowy(5, 9, taiga, 0.3125));
		Column desert = taiga;
		desert.biome = Biome.Desert;
		desert.temperature = 28;
		CHECK(snowChance(desert, 0.8125) == 0);
		Column sea = taiga;
		sea.height = 0;
		CHECK(snowChance(sea, 0.8125) == 0);
		// A thaw leaves patches: about as many snowy columns as the chance says.
		Column thaw = taiga;
		thaw.temperature = 15 + 0.5f;  // mean 15.5 - 16 - 1 = -1.5 in midwinter: chance 0.83
		float p = snowChance(thaw, 0.8125);
		int n = 0;
		for (int x = 0; x < 400; x += 4)
			for (int z = 0; z < 400; z += 4) n += snowy(x, z, thaw, 0.8125) ? 1 : 0;
		printf("  thaw: chance %.2f, %d of 10000 snowy\n", p, n);
		CHECK(p > 0.5f && p < 1 && n > 10000 * (p - 0.1f) && n < 10000 * (p + 0.1f));

		CHECK(leafStage(Foliage.Deciduous, Biome.TemperateForest, 10, 2) == LeafStage.Turning);
		CHECK(leafStage(Foliage.Deciduous, Biome.TemperateForest, 6, 2) == LeafStage.Autumn);
		CHECK(leafStage(Foliage.Deciduous, Biome.TemperateForest, 0, 3) == LeafStage.Bare);
		CHECK(leafStage(Foliage.Deciduous, Biome.TemperateForest, 6, 0) == LeafStage.Budding);
		CHECK(leafStage(Foliage.Deciduous, Biome.TemperateForest, 18, 1) == LeafStage.Green);
		CHECK(leafStage(Foliage.Deciduous, Biome.Jungle, 0, 3) == LeafStage.Green);
		CHECK(leafStage(Foliage.Evergreen, Biome.Taiga, -20, 3) == LeafStage.Green);
		CHECK(leafStage(Foliage.Withers, Biome.Grasslands, 1, 3) == LeafStage.Bare);
		CHECK(leafStage(Foliage.Withers, Biome.Grasslands, 15, 1) == LeafStage.Green);
		// The data: broadleaf trees drop their leaves; berries and nuts only come in their seasons.
		FeatureDef oak = g_features.def((ushort)g_features.find("tree_broadleaf"));
		CHECK(oak.foliage == Foliage.Deciduous && oak.models.Count == 2 && oak.models[1].leaves);
		foreach (FeatureDrop d in oak.drops)
			if (d.item == "pb:nuts") CHECK(d.seasons == kAutumnBit);
		FeatureDef bush = g_features.def((ushort)g_features.find("berry_bush"));
		CHECK(bush.foliage == Foliage.Withers && bush.models[1].seasons == (kSummerBit | kAutumnBit));
		CHECK(g_features.def((ushort)g_features.find("tree_conifer")).foliage == Foliage.Evergreen);

		// Snow on the tops of a cold chunk in winter, and none in summer.
		var s = new WorldSettings();
		s.seed = 4;
		s.generatorVersion = 4;
		var g = new WorldGen(s, g_features);
		var t = new Terrain(g);
		long cx = 0, cz = 0;
		bool found = false;
		for (long z = -100000; z < 100000 && !found; z += 997)
			for (long x = -100000; x < 100000 && !found; x += 1031) {
				Column c = g.column(x, z);
				if (c.biome == Biome.Taiga && c.height > 4) {
					cx = floorDiv(x, kChunkCells);
					cz = floorDiv(z, kChunkCells);
					found = true;
				}
			}
		CHECK(found);
		MatInfo snow = matInfo(Mat.Snow);
		int snowTops(ChunkMesh m) {
			int k = 0;
			for (int v = 0; v * 3 < m.mesh.pos.Count; ++v)
				if (m.mesh.nrm[v * 3 + 1] > 0.9f && m.mesh.col[v * 4] == snow.r && m.mesh.col[v * 4 + 1] == snow.g &&
				    m.mesh.col[v * 4 + 2] == snow.b)
					++k;
			return k;
		}
		ChunkMesh none = new(), summer = new(), winter = new();
		meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), none);
		meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), summer, 0.3125);
		meshChunk(t, cx, cz, 0, snapshotEdits(t, cx, cz), winter, 0.8125);
		printf("  taiga chunk %lld,%lld: snowy top vertices %d none, %d summer, %d winter\n", cx, cz,
		       snowTops(none), snowTops(summer), snowTops(winter));
		CHECK(snowTops(summer) == snowTops(none));
		CHECK(snowTops(winter) > snowTops(none) + 100);
		CHECK(winter.snowYear == 0.8125 && none.snowYear < 0);
		CHECK(winter.climate.swingMin >= seasonalSwing(Biome.Taiga) - 6 && winter.climate.tMax < 15);
		// The renderer re-meshes only when a new day's snow could differ.
		CHECK(winter.climate.sameSnow(0.3125, 0.30));
		CHECK(!winter.climate.sameSnow(0.3125, 0.8125));
		CHECK(winter.climate.sameSnow(-1, 0.3125));
	}

	static void testWaves() {
		Waves a = new Waves(7), b = new Waves(7), c = new Waves(8);
		CHECK(a.trains()[0].dirX == b.trains()[0].dirX && a.trains()[2].phase0 == b.trains()[2].phase0);
		CHECK(a.windX() != c.windX() || a.windZ() != c.windZ());
		// Deep-water waves (w^2 = g k), running downwind or near it.
		foreach (WaveTrain w in a.trains()) {
			CHECK(Math.Abs((double)w.omega * w.omega - Waves.kGravity * w.k) < 1e-3 * Waves.kGravity * w.k);
			CHECK(w.dirX * a.windX() + w.dirZ * a.windZ() > 0.3);
		}
		// The sea swings between calm and rough, smoothly.
		double lo = 9, hi = 0, jump = 0, prev = a.seaState(0);
		for (double t = 0; t < 200000; t += 10) {
			double st = a.seaState(t);
			lo = Math.Min(lo, st);
			hi = Math.Max(hi, st);
			jump = Math.Max(jump, Math.Abs(st - prev));
			prev = st;
		}
		CHECK(lo >= 0.45 - 1e-9 && hi <= 1.5 + 1e-9 && lo < 0.6 && hi > 1.2 && jump < 0.05);
		// Heights stay within the trains' reach; slopes match the heights; still water (scale 0) has none.
		double maxH = 0;
		for (int i = 0; i < 2000; ++i) {
			double x = (noise.unit(noise.hash(1, 1, i, 0)) - 0.5) * 2e5, z = (noise.unit(noise.hash(1, 2, i, 0)) - 0.5) * 2e5;
			double t = noise.unit(noise.hash(1, 3, i, 0)) * 1e5;
			double h = a.height(x, z, t);
			CHECK(Math.Abs(h) <= a.maxAmplitude() * a.seaState(t) + 1e-9);
			maxH = Math.Max(maxH, Math.Abs(h));
			a.slope(x, z, t, 0.7, out double dx, out double dz);
			const double e = 1e-3;
			CHECK(Math.Abs(dx - (a.height(x + e, z, t, 0.7) - a.height(x - e, z, t, 0.7)) / (2 * e)) < 1e-4);
			CHECK(Math.Abs(dz - (a.height(x, z + e, t, 0.7) - a.height(x, z - e, t, 0.7)) / (2 * e)) < 1e-4);
		}
		CHECK(maxH > 0.15 && a.height(1, 2, 3, 0) == 0);
		// The shader's sum (phases at the render origin, then floats relative to it) is the same surface, 5,000 km out.
		double worst = 0;
		for (int i = 0; i < 200; ++i) {
			double ox = 4.9e6 + i * 977.0, oz = -3.3e6 - i * 431.0, t = 123456.7 + i * 3.1;
			float px = (float)((noise.unit(noise.hash(2, 1, i, 0)) - 0.5) * 400), pz = (float)((noise.unit(noise.hash(2, 2, i, 0)) - 0.5) * 400);
			float h = 0;
			for (int k = 0; k < Waves.kTrains; ++k) {
				WaveTrain w = a.trains()[k];
				h += (float)((double)w.amp * a.seaState(t)) * sin(w.k * w.dirX * px + w.k * w.dirZ * pz + a.phaseAt(k, ox, oz, t));
			}
			worst = Math.Max(worst, Math.Abs((double)h - a.height(ox + px, oz + pz, t)));
		}
		CHECK(worst < 2e-3);
		// Swell strength: none at the waterline, full from 2.5 m down, a fifth on rivers and lakes.
		CHECK(Waves.waveScale(0, false) == 0 && Waves.waveScale(3, false) == 1);
		CHECK(Math.Abs(Waves.waveScale(3, true) - 0.2f) < 1e-6 && Waves.waveScale(1, false) > 0.2f && Waves.waveScale(1, false) < 0.8f);
		// River currents: none outside the channel; faster mid-stream, on big rivers, slower across a delta.
		float vx, vz;
		riverCurrent(20, 5, 0, 1, 0, out vx, out vz);
		CHECK(vx == 0 && vz == 0);
		riverCurrent(20, -10, 0, 0, 1, out vx, out vz);
		float mid = vz;
		CHECK(vx == 0 && mid > 0.4f && mid < 0.5f);
		riverCurrent(20, -1, 0, 0, 1, out vx, out vz);
		CHECK(vz > 0 && vz < mid * 0.6f);
		riverCurrent(140, -70, 0, 0, 1, out vx, out vz);
		float big = vz;
		CHECK(big > 1.3f && big <= 1.5f);
		riverCurrent(140, -70, 1, 0, 1, out vx, out vz);
		CHECK(Math.Abs(vz - 0.4f * big) < 1e-4f);
	}

	static void testWater() {
		var s = new WorldSettings();
		s.seed = 7;
		var g = new WorldGen(s, g_features);
		var t = new Terrain(g);
		const double z = 131000;
		int height(double x) => g.column((long)floor(x / kCellM), (long)floor(z / kCellM)).height;
		// A coast west of the start in seed 7: land to the east, a shallow shelf to the west.
		double sea = 0, land = 0;
		for (double x = -356100; x > -362000 && sea == 0; x -= 20)
			if (height(x) < -45) sea = x;
		for (double x = -356500; x < -350000 && land == 0; x += 20)
			if (height(x) >= 3) land = x;
		CHECK(sea != 0 && land != 0);
		WaterPoint ws = waterPoint(t, sea, z);
		CHECK(ws.water && !ws.frozen && !ws.inland && ws.scale == 1 && ws.depthM > 5.3 && ws.flowX == 0 && ws.flowZ == 0);
		CHECK(!waterPoint(t, land, z).water);
		// A jungle river: inland, and flowing the way the generator's river runs.
		WorldGen.River r = g.river(136444, 131859);
		CHECK(r.bank < -5 && r.width > 12);
		WaterPoint wr = waterPoint(t, 136444, 131859);
		double speed = hypot(wr.flowX, wr.flowZ);
		CHECK(wr.water && wr.inland && wr.scale < 0.21f && speed > 0.25 && speed < 1.5);
		CHECK((wr.flowX * r.flowX + wr.flowZ * r.flowZ) / speed > 0.99);

		// The surface's grid round the coast.
		CHECK(WaterSurface.levelsFor(40) == 1 && WaterSurface.levelsFor(60) == 2 && WaterSurface.levelsFor(201.6 + 9.6) == 3);
		long ai, aj;
		WaterSurface.anchorFor(0.1, -0.1, out ai, out aj);
		CHECK(ai == 0 && aj == 0);
		WaterSurface.anchorFor(19.2 * 1.6, -19.2 * 2.6, out ai, out aj);
		CHECK(ai == 32 && aj == -48);
		double cx = land - 12;  // on the shore: dry to the east, water to the west
		for (long ccx = -6; ccx <= 6; ++ccx)  // make the ground (the game streams it in)
			for (long ccz = -6; ccz <= 6; ++ccz)
				t.chunk(floorDiv((long)(cx / kCellM), kChunkCells) + ccx, floorDiv((long)(z / kCellM), kChunkCells) + ccz);
		var surf = new WaterSurface(t);
		CHECK(surf.update(cx, z, 40, 100000) > 50 && surf.tiles() > 50);
		CHECK(surf.update(cx, z, 40, 100000) == 0);  // nothing new
		for (int l = 0; l < WaterSurface.kLevels; ++l) surf.takeChanged(l);
		// Samples agree with the water at each spot: depth on wet ground, none on dry.
		int wet = 0, dry = 0, wrong = 0;
		long wi = 0, wj = 0;
		for (long j = -20; j <= 20; ++j)
			for (long i = -20; i <= 20; ++i) {
				long si = (long)floor(cx / WaterSurface.kStepM) + i, sj = (long)floor(z / WaterSurface.kStepM) + j;
				WaterPoint p = waterPoint(t, ((double)si * WaterSurface.kStepCells + 0.5) * kCellM, ((double)sj * WaterSurface.kStepCells + 0.5) * kCellM, false);
				WaterSurface.Sample smp = surf.sample(si, sj);
				if (p.water != (smp[1] > 0)) ++wrong;
				if (p.water) {
					++wet;
					wi = si;
					wj = sj;
					if (Math.Abs(smp[1] / 255.0f * WaterSurface.kDepthFull - Math.Max(p.depthM, 0.12f)) > 0.05f) ++wrong;
				} else {
					++dry;
				}
			}
		printf("  water samples by the shore: %d wet, %d dry, %d wrong\n", wet, dry, wrong);
		CHECK(wrong == 0 && wet > 100 && dry > 100);
		// The middle square: whole triangles, within its reach, foam marked along the shore only.
		List<float> pos = new(), shore = new();
		var rgba = new List<byte>();
		WaterSurface.anchorFor(cx, z, out ai, out aj);
		surf.build(0, ai, aj, pos, rgba, shore);
		int verts = pos.Count / 3;
		CHECK(verts > 0 && verts % 3 == 0 && rgba.Count == verts * 4 && shore.Count == verts * 2);
		float reach = (float)(WaterSurface.kHalfSteps * WaterSurface.kStepM) + 1e-3f;
		bool inside = true;
		int shoreVerts = 0;
		for (int v = 0; v < verts; ++v) {
			inside = inside && Math.Abs(pos[v * 3]) <= reach && Math.Abs(pos[v * 3 + 2]) <= reach && pos[v * 3 + 1] == 0;
			if (shore[v * 2] > 0) ++shoreVerts;
		}
		CHECK(inside && shoreVerts > 0 && shoreVerts < verts / 2);
		CHECK(verts < 96 * 96 * 6);  // dry squares left out
		List<float> ring = new(), ringShore = new();
		surf.build(1, ai, aj, ring, rgba, ringShore);
		for (int v = 0; v < ring.Count / 3; ++v)  // nothing inside the middle square
			CHECK(Math.Max(Math.Abs(ring[v * 3]), Math.Abs(ring[v * 3 + 2])) >= reach - 2e-3f);
		// Filling in the water redoes that chunk: the sample goes dry and the middle square is due for a rebuild.
		t.setCell(wi * WaterSurface.kStepCells, -1, wj * WaterSurface.kStepCells, Mat.Sand);
		int redone = surf.update(cx, z, 40, 100000);  // its chunk, and a neighbour when it's on the edge
		CHECK(redone >= 1 && redone <= 4);
		CHECK(surf.sample(wi, wj)[1] == 0 && surf.takeChanged(0) && !surf.takeChanged(0));
	}
}
