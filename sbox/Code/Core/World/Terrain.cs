// src/world/Terrain.hpp/.cpp. The terrain of a world: generated columns plus the player's edits (dug or placed
// cells). It is the Ground that parts stand on, so bricks snap onto the studs on top of exposed terrain cells.
//
// Coordinates: cell (x, y, z) covers ticks [10x, 10x+10) x [4y, 4y+4) x [10z, 10z+10); one stud across, one plate
// tall. Columns are generated on demand and cached per chunk; the cache is safe to read from worker threads. Edits
// belong to the main thread (the game's simulation); workers get a copy of a chunk's edits when they mesh it.
namespace PolyBrick;

public static partial class world {
	public record struct CellPos(long x, long y, long z);

	public static ulong chunkKey(long cx, long cz) => ((ulong)(uint)cx << 32) | (uint)cz;

	// A cell's key within its chunk's edits. It keeps 24 bits of x and z (the low bits; the chunk gives the rest), 16 for
	// y (+-32768 plates, 3.9 km), so it only means something together with the chunk it's filed under: cellFromKey takes
	// that chunk's key too, and gives back the cell anywhere in the world.
	public static ulong cellKey(long x, long y, long z) =>
		(((ulong)x & 0xFFFFFF) << 40) | (((ulong)y & 0xFFFF) << 24) | ((ulong)z & 0xFFFFFF);

	public static CellPos cellFromKey(ulong chunk, ulong k) {
		const ulong sign = 1ul << 15;
		long y = (long)((((k >> 24) & 0xFFFF) ^ sign) - sign);
		// The cell is one of the chunk's 32 columns along each axis: its low 24 bits pick which.
		static long unwrap(ulong low, long chunkCoord) {
			long @base = chunkCoord * kChunkCells;
			return @base + (long)((low - (ulong)@base) & 0xFFFFFF);
		}
		long cx = (int)(uint)(chunk >> 32), cz = (int)(uint)chunk;
		return new CellPos(unwrap((k >> 40) & 0xFFFFFF, cx), y, unwrap(k & 0xFFFFFF, cz));
	}

	public sealed class ChunkColumns {
		public long cx = 0, cz = 0;
		public readonly Column[] cols = TerrainL.newColumns();
		public Column at(int lx, int lz) => cols[lz * kChunkCells + lx];
	}

	// A chunk's edits: cell key -> material (Air for dug out).
	public sealed class ChunkEdits : Dictionary<ulong, Mat> {
		public ChunkEdits() {}
		public ChunkEdits(ChunkEdits other) : base(other) {}
	}

	public sealed class Terrain : Ground {
		public Terrain(WorldGen gen) { gen_ = gen; }
		public WorldGen generator() => gen_;

		// ---- Reading (any thread for columns; main thread for anything that includes edits) ----

		public ChunkColumns chunk(long cx, long cz) {
			ulong key = chunkKey(cx, cz);
			lock (cacheMu_) {
				if (cache_.TryGetValue(key, out ChunkColumns found)) return found;
			}
			var c = new ChunkColumns();
			c.cx = cx;
			c.cz = cz;
			for (int lz = 0; lz < kChunkCells; ++lz)
				for (int lx = 0; lx < kChunkCells; ++lx)
					c.cols[lz * kChunkCells + lx] = gen_.column(cx * kChunkCells + lx, cz * kChunkCells + lz);
			lock (cacheMu_) {
				if (cache_.TryGetValue(key, out ChunkColumns other)) return other;
				cache_[key] = c;
				return c;
			}
		}

		// The chunk's columns if they've been made already; null otherwise (never generates).
		public ChunkColumns cachedChunk(long cx, long cz) {
			lock (cacheMu_) {
				return cache_.TryGetValue(chunkKey(cx, cz), out ChunkColumns c) ? c : null;
			}
		}

		// One column: from its chunk if that's been made, otherwise straight from the generator (which doesn't make the
		// chunk: use chunk() for that).
		public Column column(long x, long z) {
			long cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
			ChunkColumns c = cachedChunk(cx, cz);
			if (c != null) return c.at((int)(x - cx * kChunkCells), (int)(z - cz * kChunkCells));
			// A chunk that hasn't been made: just this column, from the generator. Making all 1024 of them would take a
			// few milliseconds, and a look at one spot far out (an animal's, a tree's) mustn't stall the frame; the
			// terrain renderer's workers make the chunks about the camera.
			return gen_.column(x, z);
		}

		public Mat cell(long x, long y, long z) {
			if (edits_.Count != 0) {
				if (edits_.TryGetValue(chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells)), out ChunkEdits ce)) {
					if (ce.TryGetValue(cellKey(x, y, z), out Mat m)) return m;
				}
			}
			return baseCell(column(x, z), y);
		}
		public bool solid(long x, long y, long z) => cell(x, y, z) != Mat.Air;

		// The y just above the highest solid cell of the column (where you stand), including edits.
		public long surfaceY(long x, long z) {
			long y = baseTop(column(x, z));
			ulong ck = chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells));
			if (!edits_.TryGetValue(ck, out ChunkEdits ce)) return y;
			// Placed cells above, then dug cells at the top.
			long top = y;
			foreach (var (k, m) in ce) {
				CellPos c = cellFromKey(ck, k);
				if (c.x == x && c.z == z && m != Mat.Air && c.y + 1 > top) top = c.y + 1;
			}
			while (top > y - 4096 && !solid(x, top - 1, z)) --top;
			return top;
		}

		// Water: open cells at or below sea level that aren't dug-out land.
		public bool water(long x, long y, long z) {
			if (y >= 0) return false;
			Column c = column(x, z);
			// Open water over generated low ground. A hole dug on land below sea level stays dry (no flowing water yet).
			return c.height <= 0 && y >= c.height && !solid(x, y, z);
		}

		// Water you can reach from above: nothing solid (such as ice) between it and sea level.
		public bool openWater(long x, long y, long z) {
			if (!water(x, y, z)) return false;
			for (long k = y + 1; k < 0; ++k)  // nothing solid between it and the surface
				if (solid(x, k, z)) return false;
			return true;
		}

		// ---- Ice (main thread) ----

		// The day whose ice lies on open water (a fraction of the year, world/Climate; -1 for none). A new day closes the
		// holes cut in the ice: they freeze over again, or thaw away with the rest of it.
		public void setIceYear(double yearFraction) {
			if (yearFraction == iceYear_) return;
			iceYear_ = yearFraction;
			// Holes in the ice are the dug-out (Air) edits at kIceY over water: the new day's ice (or open water) replaces them.
			var holes = new List<CellPos>();
			foreach (var (ck, e) in edits_)
				foreach (var (k, m) in e) {
					if (m != Mat.Air) continue;
					CellPos c = cellFromKey(ck, k);
					if (c.y == kIceY && column(c.x, c.z).height <= kIceY) holes.Add(c);
				}
			foreach (CellPos c in holes) {
				editsFor(chunkKey(floorDiv(c.x, kChunkCells), floorDiv(c.z, kChunkCells))).Remove(cellKey(c.x, c.y, c.z));
				bump(c.x, c.z);
			}
		}
		public double iceYear() => iceYear_;
		// Is the water of this column frozen over today (at y = kIceY), whether or not a hole was cut in it?
		public bool frozenOver(long x, long z) => world.frozenOver(column(x, z), iceYear_);

		// ---- Editing (main thread) ----

		public void setCell(long x, long y, long z, Mat m) {
			long cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
			ChunkEdits e = editsFor(chunkKey(cx, cz));
			Mat generated = baseCell(column(x, z), y);
			if (m == generated) e.Remove(cellKey(x, y, z));
			else e[cellKey(x, y, z)] = m;
			bump(x, z);
		}

		// The edit at a cell, if there is one (never generates anything).
		public bool editAt(long x, long y, long z, ref Mat @out) {
			if (edits_.Count == 0) return false;
			if (!edits_.TryGetValue(chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells)), out ChunkEdits ce)) return false;
			if (!ce.TryGetValue(cellKey(x, y, z), out Mat m)) return false;
			@out = m;
			return true;
		}

		// Every edit, for saving; and a chunk's edits, for meshing.
		public IReadOnlyDictionary<ulong, ChunkEdits> edits() => edits_;
		public ChunkEdits chunkEdits(long cx, long cz) =>
			edits_.TryGetValue(chunkKey(cx, cz), out ChunkEdits e) ? new ChunkEdits(e) : new ChunkEdits();

		// Bumped whenever a chunk's cells change (including at its edge, which changes its neighbour's faces).
		public uint chunkVersion(long cx, long cz) => versions_.TryGetValue(chunkKey(cx, cz), out uint v) ? v : 0;

		public void clearEdits() {
			foreach (ulong k in edits_.Keys) incVersion(k);
			edits_.Clear();
			// Neighbours of edited chunks may show faces of edited cells: bump everything we know about.
			foreach (ulong k in new List<ulong>(versions_.Keys)) versions_[k] = versions_[k] + 1;
		}

		// ---- Ground (ticks) ----

		public override bool intersects(TickBox b) {
			long x0 = floorDiv(b.min.x, kStud), x1 = floorDiv(b.max.x - 1, kStud);
			long y0 = floorDiv(b.min.y, kPlate), y1 = floorDiv(b.max.y - 1, kPlate);
			long z0 = floorDiv(b.min.z, kStud), z1 = floorDiv(b.max.z - 1, kStud);
			for (long x = x0; x <= x1; ++x)
				for (long z = z0; z <= z1; ++z) {
					// Quick column test first: nothing generated that high and no edits in this chunk.
					Column c = column(x, z);
					bool edited = edits_.ContainsKey(chunkKey(floorDiv(x, kChunkCells), floorDiv(z, kChunkCells)));
					if (!edited && y0 >= baseTop(c)) continue;
					for (long y = y0; y <= y1; ++y)
						if (solid(x, y, z)) return true;
				}
			return false;
		}

		public override bool studAt(IVec3 p) {
			if (floorMod(p.x, kStud) != kStud / 2 || floorMod(p.z, kStud) != kStud / 2 || floorMod(p.y, kPlate) != 0)
				return false;
			long x = floorDiv(p.x, kStud), z = floorDiv(p.z, kStud), y = p.y / kPlate;
			return solid(x, y - 1, z) && !solid(x, y, z);
		}

		public override void studsNear(TickBox b, Action<IVec3> f) {
			long x0 = floorDiv(b.min.x - kStud, kStud), x1 = floorDiv(b.max.x + kStud, kStud);
			long z0 = floorDiv(b.min.z - kStud, kStud), z1 = floorDiv(b.max.z + kStud, kStud);
			// A stud stands on top of a cell, 2 ticks tall: only cells whose top is within the box's height matter.
			long y0 = floorDiv(b.min.y - 2, kPlate), y1 = floorDiv(b.max.y, kPlate);
			for (long x = x0; x <= x1; ++x)
				for (long z = z0; z <= z1; ++z)
					for (long y = y0; y <= y1; ++y)
						if (solid(x, y - 1, z) && !solid(x, y, z)) f(new IVec3(x * kStud + kStud / 2, y * kPlate, z * kStud + kStud / 2));
		}

		public override bool raycast(DVec3 o, DVec3 d, double maxT, ref double t, ref Dir face) {
			var c = new CellPos();
			return raycastCell(o, d, maxT, ref t, ref face, ref c);
		}

		// The same ray, also giving the cell that was hit.
		public bool raycastCell(DVec3 o, DVec3 d, double maxT, ref double tOut, ref Dir face, ref CellPos hitCell) {
			// Amanatides-Woo through cells, in cell units (x and z in studs, y in plates).
			var O = TerrainL.t_o ??= new double[3];
			var D = TerrainL.t_d ??= new double[3];
			var c = TerrainL.t_c ??= new long[3];
			var step = TerrainL.t_step ??= new long[3];
			var tMax = TerrainL.t_tMax ??= new double[3];
			var tDelta = TerrainL.t_tDelta ??= new double[3];
			O[0] = o.x / kStud; O[1] = o.y / kPlate; O[2] = o.z / kStud;
			D[0] = d.x / kStud; D[1] = d.y / kPlate; D[2] = d.z / kStud;
			c[0] = (long)floor(O[0]); c[1] = (long)floor(O[1]); c[2] = (long)floor(O[2]);
			for (int k = 0; k < 3; ++k) {
				if (D[k] > 0) {
					step[k] = 1;
					tMax[k] = ((double)(c[k] + 1) - O[k]) / D[k];
					tDelta[k] = 1.0 / D[k];
				} else if (D[k] < 0) {
					step[k] = -1;
					tMax[k] = (O[k] - (double)c[k]) / -D[k];
					tDelta[k] = -1.0 / D[k];
				} else {
					step[k] = 0;
					tMax[k] = tDelta[k] = double.PositiveInfinity;
				}
			}
			if (solid(c[0], c[1], c[2])) return false;  // starting inside the ground
			if (!isfinite(maxT)) maxT = 1e7;
			for (int i = 0; i < 20000; ++i) {
				int k = tMax[0] < tMax[1] ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
				double t = tMax[k];
				if (t > maxT) return false;
				c[k] += step[k];
				tMax[k] += tDelta[k];
				if (solid(c[0], c[1], c[2])) {
					tOut = t;
					face = k == 0 ? (step[0] > 0 ? Dir.NegX : Dir.PosX)
					     : k == 1 ? (step[1] > 0 ? Dir.NegY : Dir.PosY) : (step[2] > 0 ? Dir.NegZ : Dir.PosZ);
					hitCell = new CellPos(c[0], c[1], c[2]);
					return true;
				}
			}
			return false;
		}

		// Drops cached columns of chunks farther than `keepRadius` chunks from (cx, cz).
		public void trimCache(long cx, long cz, int keepRadius) {
			lock (cacheMu_) {
				var drop = new List<ulong>();
				foreach (var (k, c) in cache_)
					if (llabs(c.cx - cx) > keepRadius || llabs(c.cz - cz) > keepRadius) drop.Add(k);
				foreach (ulong k in drop) cache_.Remove(k);
			}
		}

		// Chunks of generated columns held in memory.
		public int cachedChunks() {
			lock (cacheMu_) {
				return cache_.Count;
			}
		}

		// Generated, with today's ice.
		Mat baseCell(Column c, long y) {
			Mat m = c.materialAt((int)y);
			if (y == kIceY && m == Mat.Air && world.frozenOver(c, iceYear_)) return Mat.Ice;
			return m;
		}
		long baseTop(Column c) => world.frozenOver(c, iceYear_) ? (long)kIceY + 1 : c.height;

		void bump(long x, long z) {
			// This chunk, and any neighbour whose faces touch this cell.
			long cx = floorDiv(x, kChunkCells), cz = floorDiv(z, kChunkCells);
			incVersion(chunkKey(cx, cz));
			long lx = x - cx * kChunkCells, lz = z - cz * kChunkCells;
			if (lx == 0) incVersion(chunkKey(cx - 1, cz));
			if (lx == kChunkCells - 1) incVersion(chunkKey(cx + 1, cz));
			if (lz == 0) incVersion(chunkKey(cx, cz - 1));
			if (lz == kChunkCells - 1) incVersion(chunkKey(cx, cz + 1));
		}
		void incVersion(ulong k) {
			versions_.TryGetValue(k, out uint v);
			versions_[k] = v + 1;
		}
		ChunkEdits editsFor(ulong k) {
			if (!edits_.TryGetValue(k, out ChunkEdits e)) edits_[k] = e = new ChunkEdits();
			return e;
		}

		const long kStud = kTicksPerStud, kPlate = kTicksPerPlate;

		readonly WorldGen gen_;
		double iceYear_ = -1;
		readonly object cacheMu_ = new object();
		readonly Dictionary<ulong, ChunkColumns> cache_ = new();
		readonly Dictionary<ulong, ChunkEdits> edits_ = new();  // chunk key -> its edits
		readonly Dictionary<ulong, uint> versions_ = new();
	}
}

static class TerrainL {
	public static world.Column[] newColumns() {
		var c = new world.Column[world.kChunkCells * world.kChunkCells];
		for (int i = 0; i < c.Length; ++i) c[i] = new world.Column();
		return c;
	}
	// raycastCell's scratch, per thread.
	[ThreadStatic] public static double[] t_o, t_d, t_tMax, t_tDelta;
	[ThreadStatic] public static long[] t_c, t_step;
}
