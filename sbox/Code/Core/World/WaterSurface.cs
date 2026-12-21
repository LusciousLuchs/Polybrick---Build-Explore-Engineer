// src/world/WaterSurface.hpp/.cpp. The water surface around the camera, as data for the renderer: what the water is
// like on a 1.2 m grid (depth, swell strength, river current), kept per chunk, and the rings of mesh that carry it.
//
// The mesh is a set of square rings around an anchor that moves in 19.2 m steps: the middle square has a vertex every
// 1.2 m out to 57.6 m, and each ring round it has half as many, twice as far apart, out to twice the distance. A
// vertex stays put in the world until the anchor moves, so the water under you never shimmers as you walk. Each vertex
// carries four bytes: the swell's strength (0 at the shore, under ice and mostly on rivers), the depth (to 8 m), and
// the current (x and z, -2..2 m/s); and how close it is to dry land, for foam. Land and ice get depth 0, which the
// shader draws as no water at all.
//
// Everything here reads the terrain on the main thread; nothing is uploaded to the GPU (the renderer does).
namespace PolyBrick;

public static partial class world {
	public sealed class WaterSurface {
		public const int kStepCells = 4;                        // cells between vertices of the middle square
		public const double kStepM = kStepCells * kCellM;       // 1.2 m
		public const int kHalfSteps = 48;                       // the middle square reaches 48 steps (57.6 m) out
		public const int kLevels = 5;                           // the middle square and four rings: out to 921.6 m
		public const int kAnchorSteps = 16;                     // the anchor moves in 16 steps (19.2 m), the coarsest spacing
		public const int kTileSide = kChunkCells / kStepCells;  // 8 x 8 samples a chunk
		public const float kDepthFull = 8.0f;                   // the depth byte's full scale (metres)

		// Swell, depth, current x, current z.
		public record struct Sample(byte s0, byte s1, byte s2, byte s3) {
			public byte this[int i] => i switch { 0 => s0, 1 => s1, 2 => s2, _ => s3 };
		}

		public WaterSurface(Terrain terrain) { terrain_ = terrain; }

		// Brings the samples of the chunks within `reach` metres of (x, z) up to date, nearest first, working out at most
		// `maxTiles` chunks. Chunks the terrain hasn't made yet are skipped (their water reads as open sea); edits and a
		// new day's ice redo the chunks they change. Returns the number of chunks worked out.
		public int update(double x, double z, double reach, int maxTiles) {
			anchorFor(x, z, out lastAi_, out lastAj_);
			long ccx = floorDiv((long)floor(x / kCellM), kChunkCells), ccz = floorDiv((long)floor(z / kCellM), kChunkCells);
			long R = (long)ceil(reach / (kChunkCells * kCellM)) + 1;
			// Forget chunks well out of reach.
			var drop = new List<ulong>();
			foreach (ulong k in tiles_.Keys) {
				long cx = (int)(uint)(k >> 32), cz = (int)(uint)k;
				if (llabs(cx - ccx) > R + 2 || llabs(cz - ccz) > R + 2) drop.Add(k);
			}
			foreach (ulong k in drop) {
				tiles_.Remove(k);
				lastTile_ = null;
				lastKey_ = ~0ul;
			}
			double ice = terrain_.iceYear();
			int done = 0;
			for (long r = 0; r <= R; ++r)
				for (long dz = -r; dz <= r; ++dz)
					for (long dx = -r; dx <= r; ++dx) {
						if (max(llabs(dx), llabs(dz)) != r) continue;
						long cx = ccx + dx, cz = ccz + dz;
						ulong key = chunkKey(cx, cz);
						uint version = terrain_.chunkVersion(cx, cz);
						bool have = tiles_.TryGetValue(key, out Tile t);
						if (have && t.version == version && t.iceYear == ice) continue;
						if (done >= maxTiles) return done;
						ChunkColumns cols = terrain_.cachedChunk(cx, cz);
						if (cols == null) continue;
						if (!have) tiles_[key] = t = new Tile();
						fill(cx, cz, cols, t);
						t.version = version;
						t.iceYear = ice;
						markChanged(cx, cz);
						++done;
					}
			return done;
		}

		// Has any sample changed since the last call, within this many metres of the anchor (square)? Clears the flags.
		public bool takeChanged(int level) {
			bool c = changed_[level];
			changed_[level] = false;
			return c;
		}

		// The anchor for a camera at (x, z): in steps, a multiple of kAnchorSteps.
		public static void anchorFor(double x, double z, out long ai, out long aj) {
			double span = kStepM * kAnchorSteps;
			ai = (long)floor(x / span + 0.5) * kAnchorSteps;
			aj = (long)floor(z / span + 0.5) * kAnchorSteps;
		}
		// How far a level reaches from the anchor, in steps.
		public static long levelHalfSteps(int level) => (long)kHalfSteps << level;
		// How many levels it takes to cover `distance` metres around a camera anywhere within the anchor's step.
		public static int levelsFor(double distance) {
			// The camera can be half an anchor step off the anchor along either axis.
			double off = kStepM * kAnchorSteps * 0.5;
			for (int l = 0; l < kLevels; ++l)
				if ((double)levelHalfSteps(l) * kStepM - off >= distance) return l + 1;
			return kLevels;
		}

		// The sample at step (i, j) (world cell 4i, 4j).
		public Sample sample(long i, long j) {
			long cx = floorDiv(i, kTileSide), cz = floorDiv(j, kTileSide);
			ulong key = chunkKey(cx, cz);
			if (key != lastKey_) {
				lastTile_ = tiles_.TryGetValue(key, out Tile t) ? t : null;
				lastKey_ = key;
			}
			if (lastTile_ == null) return WaterL.kOpenSea;
			return lastTile_.s[(j - cz * kTileSide) * kTileSide + (i - cx * kTileSide)];
		}

		// Level `level`'s triangles around the anchor: positions (x, 0, z) in metres relative to the anchor, a colour per
		// vertex (the sample), and texture coordinates whose u is 1 where the water meets dry land and 0 away from it.
		// Triangles face up (counter-clockwise seen from above).
		public void build(int level, long ai, long aj, List<float> pos, List<byte> rgba, List<float> shore) {
			pos.Clear();
			rgba.Clear();
			shore.Clear();
			long step = 1L << level, H = levelHalfSteps(level), inner = level == 0 ? 0 : levelHalfSteps(level - 1);
			// Every vertex's sample, with a border of one more all round for the shore test.
			long n = 2 * H / step + 1, w = n + 2;
			var g = new Sample[w * w];
			for (long m = 0; m < w; ++m)
				for (long k = 0; k < w; ++k)
					g[m * w + k] = sample(ai - H + (k - 1) * step, aj - H + (m - 1) * step);
			Sample at(long k, long m) => g[(m + 1) * w + (k + 1)];
			// Shore: water next to dry land (any of its eight neighbours), where the foam gathers.
			float shoreAt(long k, long m) {
				if (at(k, m)[1] == 0) return 1.0f;
				int dry = 0;
				for (int dm = -1; dm <= 1; ++dm)
					for (int dk = -1; dk <= 1; ++dk)
						if ((dk != 0 || dm != 0) && at(k + dk, m + dm)[1] == 0) ++dry;
				return min(1.0f, (float)dry * 0.5f);
			}
			float s = (float)kStepM;
			void put(float x, float z, Sample v, float sh) {
				pos.Add(x); pos.Add(0.0f); pos.Add(z);
				rgba.Add(v.s0); rgba.Add(v.s1); rgba.Add(v.s2); rgba.Add(v.s3);
				shore.Add(sh); shore.Add(0.0f);
			}
			for (long m = 0; m + 1 < n; ++m)
				for (long k = 0; k + 1 < n; ++k) {
					long qi = -H + k * step, qj = -H + m * step;
					if (level > 0 && qi >= -inner && qi + step <= inner && qj >= -inner && qj + step <= inner) continue;
					Sample a = at(k, m), d = at(k + 1, m), b = at(k, m + 1), c = at(k + 1, m + 1);
					if (a[1] == 0 && b[1] == 0 && c[1] == 0 && d[1] == 0) continue;  // all dry
					float x0 = (float)qi * s, x1 = (float)(qi + step) * s, z0 = (float)qj * s, z1 = (float)(qj + step) * s;
					float sa = shoreAt(k, m), sb = shoreAt(k, m + 1), sc = shoreAt(k + 1, m + 1), sd = shoreAt(k + 1, m);
					put(x0, z0, a, sa); put(x0, z1, b, sb); put(x1, z1, c, sc);
					put(x0, z0, a, sa); put(x1, z1, c, sc); put(x1, z0, d, sd);
				}
		}

		public int tiles() => tiles_.Count;

		sealed class Tile {
			public readonly Sample[] s = new Sample[kTileSide * kTileSide];
			public uint version = 0;
			public double iceYear = -2;
		}

		void fill(long cx, long cz, ChunkColumns cols, Tile t) {
			// Rivers (version 5 worlds): one look at the river in each quarter of the chunk.
			var inland = new bool[2, 2];
			var fx = new float[2, 2];
			var fz = new float[2, 2];
			for (int qj = 0; qj < 2; ++qj)
				for (int qi = 0; qi < 2; ++qi) {
					double x = ((double)(cx * kChunkCells) + 8 + 16 * qi) * kCellM, z = ((double)(cz * kChunkCells) + 8 + 16 * qj) * kCellM;
					WorldGen.River r = terrain_.generator().river(x, z);
					inland[qj, qi] = r.bank < 0;
					riverCurrent(r.width, r.bank, r.delta, r.flowX, r.flowZ, out fx[qj, qi], out fz[qj, qi]);
				}
			for (int sj = 0; sj < kTileSide; ++sj)
				for (int si = 0; si < kTileSide; ++si) {
					int lx = si * kStepCells, lz = sj * kStepCells;
					long X = cx * kChunkCells + lx, Z = cz * kChunkCells + lz;
					Column col = cols.at(lx, lz);
					if (col.height > 0 || !terrain_.water(X, -1, Z) ||
					    (terrain_.frozenOver(X, Z) && terrain_.cell(X, kIceY, Z) == Mat.Ice)) {
						t.s[sj * kTileSide + si] = WaterL.kDry;
						continue;
					}
					float depth = (float)(-(double)col.height * kPlateM);
					int qi = si * 2 / kTileSide, qj = sj * 2 / kTileSide;
					t.s[sj * kTileSide + si] = new Sample(WaterL.toByte(Waves.waveScale(depth, inland[qj, qi])), WaterL.toByte(max(depth, 0.12f) / kDepthFull),
					                                      WaterL.currentByte(fx[qj, qi]), WaterL.currentByte(fz[qj, qi]));
				}
		}

		void markChanged(long cx, long cz) {
			// The chunk's middle, in steps from the anchor, and its half-size in steps.
			long half = kTileSide / 2;
			long di = cx * kTileSide + half - lastAi_, dj = cz * kTileSide + half - lastAj_;
			long d = max(llabs(di), llabs(dj));
			for (int l = 0; l < kLevels; ++l) {
				long outer = levelHalfSteps(l), inner = l == 0 ? -1 : levelHalfSteps(l - 1);
				if (d - half <= outer && d + half >= inner) changed_[l] = true;
			}
		}

		readonly Terrain terrain_;
		readonly Dictionary<ulong, Tile> tiles_ = new();
		long lastAi_ = 0, lastAj_ = 0;
		readonly bool[] changed_ = new bool[kLevels];
		Tile lastTile_ = null;
		ulong lastKey_ = ~0ul;
	}
}

static class WaterL {
	public static readonly world.WaterSurface.Sample kOpenSea = new(255, 255, 128, 128);  // not worked out yet: open, deep sea
	public static readonly world.WaterSurface.Sample kDry = new(0, 0, 128, 128);

	public static byte toByte(float v) => (byte)G.lround(G.clamp(v, 0.0f, 1.0f) * 255.0f);
	public static byte currentByte(float v) => toByte(v / 4.0f + 0.5f);
}
