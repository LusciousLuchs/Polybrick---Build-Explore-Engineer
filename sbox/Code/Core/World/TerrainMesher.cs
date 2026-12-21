// src/world/TerrainMesher.hpp/.cpp. Turns a chunk of terrain into one triangle list, ready to upload, with each
// material's colour on its vertices (the renderer draws faces that face up with a stud texture and the rest with a
// plate-side texture, in one draw call). UVs count studs across and plates up. Flat tops are merged into rectangles,
// and side walls into strips, so a chunk costs triangles only where the ground steps.
//
// Runs on worker threads: it reads only generated columns (thread-safe) and a snapshot of the player's edits taken on
// the main thread. Level of detail `lod` 0 is full detail; lod 1 and 2 merge 2 x 2 and 4 x 4 columns into one, for
// distant chunks (edits are ignored there).
namespace PolyBrick;

public static partial class world {
	public sealed class MeshArrays {
		public List<float> pos = new(), nrm = new(), uv = new();  // unindexed triangles
		public List<byte> col = new();                            // RGBA per vertex
		public bool empty() => pos.Count == 0;
		public int triangles() => pos.Count / 9;
	}

	// The range of a chunk's yearly mean temperatures and seasonal swings, so the renderer can tell whether another day's
	// snow could look different there.
	public sealed class ChunkClimate {
		public float tMin = 0, tMax = 0, swingMin = 0, swingMax = 0;
		public bool water = false, sea = false;  // has open water; some of it is the sea's

		// The coldest and warmest daily mean any column of the chunk could have on that day.
		void meanRange(double yf, out float lo, out float hi) {
			float c = seasonCurve(yf);
			float a = swingMin * c, b = swingMax * c;
			lo = tMin + min(a, b) - 1;
			hi = tMax + max(a, b) - 1;
		}

		// Could snow lie anywhere in it that day?
		public bool snowPossible(double yf) {
			if (yf < 0) return false;
			meanRange(yf, out float lo, out _);
			return lo < 1.0f;  // snowChance is 0 at +1 C and warmer
		}
		// Does it lie on every dry column that day?
		public bool snowEverywhere(double yf) {
			if (yf < 0) return false;
			meanRange(yf, out _, out float hi);
			return hi <= -2.0f;  // snowChance is 1 at -2 C and colder (water aside, which never changes)
		}
		// Is all its open water frozen that day (or is there none)?
		public bool iceEverywhere(double yf) {
			if (!water) return true;
			if (yf < 0) return false;
			meanRange(yf, out _, out float hi);
			return hi <= (sea ? -6.0f : -2.0f);  // freezeBelow() of its warmest water
		}
		// Would the chunk look the same with the snow and ice of day a as of day b (fractions of the year; -1 for none)?
		public bool sameSnow(double a, double b) {
			if (a == b) return true;
			// Water freezes only on days colder than any that bring snow.
			if (!snowPossible(a) && !snowPossible(b)) return true;
			return snowEverywhere(a) && snowEverywhere(b) && iceEverywhere(a) && iceEverywhere(b);
		}
	}

	public sealed class ChunkMesh {
		public long cx = 0, cz = 0;
		public int lod = 0;
		public uint version = 0;
		// Positions are metres from the chunk's corner (cx * kChunkCells, 0, cz * kChunkCells cells), so they stay
		// precise in floats however far out the chunk is; draw it moved there. Texture coordinates are in cells, from the
		// corner too.
		public MeshArrays mesh = new();
		public float minY = 0, maxY = 0;   // metres, for culling
		public double snowYear = -1;       // the fraction of the year its snow is for (-1: none)
		public ChunkClimate climate = new();
		public int triangles() => mesh.triangles();
	}

	// The edits in a chunk and the ring of chunks around it, by column.
	public sealed class EditSnapshot {
		public Dictionary<ulong, List<(int y, Mat m)>> columns = new();  // column key -> (y, mat)
		public static ulong key(long x, long z) => chunkKey(x, z);
	}

	public static EditSnapshot snapshotEdits(Terrain t, long cx, long cz) {
		var s = new EditSnapshot();
		for (long dx = -1; dx <= 1; ++dx)
			for (long dz = -1; dz <= 1; ++dz) {
				ulong ck = chunkKey(cx + dx, cz + dz);
				if (!t.edits().TryGetValue(ck, out ChunkEdits e)) continue;
				foreach (var (k, m) in e) {
					CellPos c = cellFromKey(ck, k);
					ulong key = EditSnapshot.key(c.x, c.z);
					if (!s.columns.TryGetValue(key, out var list)) s.columns[key] = list = new List<(int, Mat)>();
					list.Add(((int)c.y, m));
				}
			}
		return s;
	}

	// snowYear: the fraction of the year to lay snow and ice for (world/Climate); -1 for none.
	public static void meshChunk(Terrain t, long cx, long cz, int lod, EditSnapshot edits, ChunkMesh @out, double snowYear = -1) {
		lod = clamp(lod, 0, 2);
		int S = 1 << lod;               // cells per block
		int N = kChunkCells / S;        // blocks per chunk side
		@out.cx = cx;
		@out.cz = cz;
		@out.lod = lod;
		@out.mesh = new MeshArrays();
		var b = new MeshL.Builder();
		b.ox = (double)(cx * kChunkCells);
		b.oz = (double)(cz * kChunkCells);

		// Columns for the chunk plus a one-block border (for the sides at the chunk's edge).
		int W = N + 2;
		var cols = new MeshL.ColumnRuns[W * W];
		ChunkColumns own = lod == 0 ? t.chunk(cx, cz) : null;
		for (int bz = -1; bz <= N; ++bz)
			for (int bx = -1; bx <= N; ++bx) {
				var c = cols[(bz + 1) * W + (bx + 1)] = new MeshL.ColumnRuns();
				long x = cx * kChunkCells + (long)bx * S + S / 2;
				long z = cz * kChunkCells + (long)bz * S + S / 2;
				if (lod == 0) {
					bool inside = bx >= 0 && bz >= 0 && bx < N && bz < N;
					c.col = inside ? own.at(bx, bz) : t.column(x, z);
					if (edits.columns.TryGetValue(EditSnapshot.key(x, z), out var list)) c.edits = list;
				} else {
					c.col = t.generator().column(x, z);
				}
				// Today's ice on open water, unless an edit (a hole cut in it, or something placed there) says otherwise.
				if (frozenOver(c.col, snowYear)) {
					bool edited = false;
					if (c.edits != null)
						foreach (var (y, m) in c.edits) edited = edited || y == kIceY;
					if (!edited) {
						if (c.edits != null) c.own = new List<(int, Mat)>(c.edits);
						c.own.Add((kIceY, Mat.Ice));
						c.edits = c.own;
					}
				}
				MeshL.buildRuns(c);
			}
		MeshL.ColumnRuns at(int bx, int bz) => cols[(bz + 1) * W + (bx + 1)];

		// The chunk's climate, for deciding later whether a new day's snow could change it.
		@out.snowYear = snowYear;
		ChunkClimate cl = @out.climate;
		cl.tMin = cl.swingMin = 1e9f;
		cl.tMax = cl.swingMax = -1e9f;
		for (int bz = 0; bz < N; ++bz)
			for (int bx = 0; bx < N; ++bx) {
				Column col = at(bx, bz).col;
				cl.tMin = min(cl.tMin, col.temperature);
				cl.tMax = max(cl.tMax, col.temperature);
				float sw = seasonalSwing(col.biome);
				cl.swingMin = min(cl.swingMin, sw);
				cl.swingMax = max(cl.swingMax, sw);
				if (col.height <= kIceY) {
					cl.water = true;
					cl.sea = cl.sea || col.biome == Biome.Ocean;
				}
			}

		// Tops, merged into rectangles of the same height and material. Snow lies on the uppermost one in a cold season.
		var tops = new SortedDictionary<(int, int), ulong[]>();
		for (int bz = 0; bz < N; ++bz)
			for (int bx = 0; bx < N; ++bx) {
				MeshL.ColumnRuns c = at(bx, bz);
				for (int i = 0; i < c.n; ++i) {
					int y = c.runs[i].hi;
					Mat m = c.mat(y - 1);
					if (i == c.n - 1 && snowYear >= 0 && m != Mat.Snow && m != Mat.Ice) {
						long x = cx * kChunkCells + (long)bx * S + S / 2;
						long z = cz * kChunkCells + (long)bz * S + S / 2;
						if (y > 0 && snowy(x, z, c.col, snowYear)) m = Mat.Snow;
					}
					var key = (y, (int)m);
					if (!tops.TryGetValue(key, out ulong[] mask)) tops[key] = mask = new ulong[kChunkCells * kChunkCells / 64];
					MeshL.set(mask, bz * N + bx);
				}
			}
		double ox = (double)(cx * kChunkCells), oz = (double)(cz * kChunkCells);
		foreach (var (key, mask) in tops) {
			ulong[] bits = (ulong[])mask.Clone();
			MeshArrays m = @out.mesh;
			Mat mat = (Mat)key.Item2;
			for (int bz = 0; bz < N; ++bz)
				for (int bx = 0; bx < N; ++bx) {
					if (!MeshL.test(bits, bz * N + bx)) continue;
					int w = 1;
					while (bx + w < N && MeshL.test(bits, bz * N + bx + w)) ++w;
					int h = 1;
					for (;;) {
						if (bz + h >= N) break;
						bool row = true;
						for (int k = 0; k < w && row; ++k) row = MeshL.test(bits, (bz + h) * N + bx + k);
						if (!row) break;
						++h;
					}
					for (int j = 0; j < h; ++j)
						for (int k = 0; k < w; ++k) MeshL.reset(bits, (bz + j) * N + bx + k);
					b.flat(m, mat, ox + bx * S, ox + (bx + w) * S, oz + bz * S, oz + (bz + h) * S, key.Item1, true);
				}
		}

		// Undersides (overhangs left by digging) and sides.
		int[] dxs = { 1, -1, 0, 0 }, dzs = { 0, 0, 1, -1 };
		for (int bz = 0; bz < N; ++bz)
			for (int bx = 0; bx < N; ++bx) {
				MeshL.ColumnRuns c = at(bx, bz);
				double x0 = ox + bx * S, x1 = x0 + S, z0 = oz + bz * S, z1 = z0 + S;
				for (int i = 0; i < c.n; ++i) {
					int lo = c.runs[i].lo;
					if (lo > MeshL.kBottom) b.flat(@out.mesh, c.mat(lo), x0, x1, z0, z1, lo, false);
				}
				for (int d = 0; d < 4; ++d) {
					int nx = bx + dxs[d], nz = bz + dzs[d];
					MeshL.ColumnRuns nb = at(nx, nz);
					bool edge = nx < 0 || nz < 0 || nx >= N || nz >= N;
					// At the chunk's edge, hang the wall a little lower than the neighbour, so chunks drawn at different
					// detail don't leave cracks between them.
					int skirt = edge ? 2 * S : 0;
					for (int i = 0; i < c.n; ++i) {
						int lo = c.runs[i].lo, hi = c.runs[i].hi;
						// Subtract the neighbour's solid runs from [lo, hi), walking down from the top.
						int y = hi;
						while (y > lo) {
							// The neighbour's run that covers y - 1, if any.
							int coverLo = 0;
							bool covered = false;
							for (int j = 0; j < nb.n; ++j) {
								int nlo = nb.runs[j].lo, nhi = nb.runs[j].hi;
								if (j == nb.n - 1) nhi -= skirt;
								if (y - 1 >= nlo && y - 1 < nhi) {
									covered = true;
									coverLo = nlo;
								}
							}
							if (covered) {
								y = coverLo;
								continue;
							}
							// Exposed from y down to the next neighbour run (or this run's bottom).
							int stop = lo;
							for (int j = 0; j < nb.n; ++j) {
								int nhi = nb.runs[j].hi;
								if (j == nb.n - 1) nhi -= skirt;
								if (nhi < y && nhi > stop) stop = nhi;
							}
							stop = max(stop, max(lo, y - 512));  // never a wall deeper than ~60 m
							// Split by material, top down.
							int top = y;
							Mat cur = c.mat(y - 1);
							for (int k = y - 1; k >= stop; --k) {
								Mat mk = c.mat(k);
								if (mk != cur) {
									b.wall(cur, x0, x1, z0, z1, d, k + 1, top);
									top = k + 1;
									cur = mk;
								}
							}
							b.wall(cur, x0, x1, z0, z1, d, stop, top);
							y = stop;
							if (y <= lo) break;
						}
					}
				}
			}
		b.flush(@out.mesh);
		@out.minY = b.minY;
		@out.maxY = b.maxY;
	}
}

static class MeshL {
	public const int kBottom = -100000;  // "solid all the way down"

	public static bool test(ulong[] bits, int i) => (bits[i >> 6] >> (i & 63) & 1) != 0;
	public static void set(ulong[] bits, int i) => bits[i >> 6] |= 1ul << (i & 63);
	public static void reset(ulong[] bits, int i) => bits[i >> 6] &= ~(1ul << (i & 63));

	// A column's solid cells as intervals [lo, hi), lowest first, and its materials.
	public sealed class ColumnRuns {
		public world.Column col = new();
		public (int lo, int hi)[] runs = new (int, int)[8];
		public int n = 0;
		public List<(int y, world.Mat m)> edits = null;
		public List<(int y, world.Mat m)> own = new();  // the edits plus today's ice, when the water is frozen

		public world.Mat mat(int y) {
			if (edits != null)
				foreach (var (ey, m) in edits)
					if (ey == y) return m;
			return col.materialAt(y);
		}
		public int top() => n != 0 ? runs[n - 1].hi : kBottom;
	}

	public static void buildRuns(ColumnRuns c) {
		c.n = 1;
		c.runs[0] = (kBottom, c.col.height);
		if (c.edits == null || c.edits.Count == 0) return;
		// Apply the edits in height order: carve out air, add solid cells, then merge neighbours.
		var e = new List<(int y, world.Mat m)>(c.edits);
		G.sort(e, (a, b) => a.y < b.y);
		var r = new List<(int lo, int hi)> { (kBottom, c.col.height) };
		foreach (var (y, m) in e) {
			var next = new List<(int lo, int hi)>();
			bool inside = false;
			foreach (var iv in r) {
				if (y >= iv.lo && y < iv.hi) {
					inside = true;
					if (m == world.Mat.Air) {
						if (iv.lo < y) next.Add((iv.lo, y));
						if (y + 1 < iv.hi) next.Add((y + 1, iv.hi));
						continue;
					}
				}
				next.Add(iv);
			}
			if (!inside && m != world.Mat.Air) next.Add((y, y + 1));
			G.sort(next, (a, b) => a.lo < b.lo || (a.lo == b.lo && a.hi < b.hi));
			r.Clear();
			foreach (var iv in next) {
				if (r.Count != 0 && r[r.Count - 1].hi >= iv.lo) r[r.Count - 1] = (r[r.Count - 1].lo, G.max(r[r.Count - 1].hi, iv.hi));
				else r.Add(iv);
			}
		}
		// Keep the topmost few (anything deeper is buried out of sight).
		int keep = G.min(r.Count, c.runs.Length);
		c.n = keep;
		for (int i = 0; i < keep; ++i) c.runs[i] = r[r.Count - keep + i];
	}

	// A side wall to emit: on the face of block columns facing `dir`, from plate y0 to y1, along [t0, t1) cells.
	public struct Wall {
		public int dir;
		public double plane;
		public int y0, y1;
		public world.Mat mat;
		public double t0, t1;
	}

	public sealed class Builder {
		public double ox = 0, oz = 0;  // the chunk's corner, in cells: vertices are made relative to it
		public float minY = 1e9f, maxY = -1e9f;
		readonly byte[] rgba = { 255, 255, 255, 255 };
		readonly List<Wall> walls = new();
		readonly float[] p = new float[12], t = new float[8], n = new float[3];

		void colour(world.Mat m) {
			world.MatInfo mi = world.matInfo(m);
			rgba[0] = mi.r;
			rgba[1] = mi.g;
			rgba[2] = mi.b;
		}

		static readonly int[][] kOrder = { new[] { 0, 1, 2, 0, 2, 3 }, new[] { 0, 2, 1, 0, 3, 2 } };

		// A quad with corners in order around its edge (p: 4 x 3, t: 4 x 2); flipped if needed so it faces along `n`.
		void quad(world.MeshArrays m) {
			float ax = p[3] - p[0], ay = p[4] - p[1], az = p[5] - p[2];
			float bx = p[6] - p[0], by = p[7] - p[1], bz = p[8] - p[2];
			float cx = ay * bz - az * by, cy = az * bx - ax * bz, cz = ax * by - ay * bx;
			bool flip = cx * n[0] + cy * n[1] + cz * n[2] < 0;
			foreach (int i in kOrder[flip ? 1 : 0]) {
				m.pos.Add(p[i * 3]); m.pos.Add(p[i * 3 + 1]); m.pos.Add(p[i * 3 + 2]);
				m.nrm.Add(n[0]); m.nrm.Add(n[1]); m.nrm.Add(n[2]);
				m.uv.Add(t[i * 2]); m.uv.Add(t[i * 2 + 1]);
				m.col.Add(rgba[0]); m.col.Add(rgba[1]); m.col.Add(rgba[2]); m.col.Add(rgba[3]);
				minY = G.min(minY, p[i * 3 + 1]);
				maxY = G.max(maxY, p[i * 3 + 1]);
			}
		}

		void setP(int i, float x, float y, float z) { p[i * 3] = x; p[i * 3 + 1] = y; p[i * 3 + 2] = z; }
		void setT(int i, float u, float v) { t[i * 2] = u; t[i * 2 + 1] = v; }

		// Horizontal face at plate height y over cells [x0, x1) x [z0, z1).
		public void flat(world.MeshArrays m, world.Mat mat, double x0, double x1, double z0, double z1, int y, bool up) {
			x0 -= ox; x1 -= ox; z0 -= oz; z1 -= oz;
			float X0 = (float)(x0 * world.kCellM), X1 = (float)(x1 * world.kCellM), Z0 = (float)(z0 * world.kCellM), Z1 = (float)(z1 * world.kCellM);
			float Y = (float)(y * G.kPlateM);
			setP(0, X0, Y, Z0); setP(1, X0, Y, Z1); setP(2, X1, Y, Z1); setP(3, X1, Y, Z0);
			setT(0, (float)x0, (float)z0); setT(1, (float)x0, (float)z1); setT(2, (float)x1, (float)z1); setT(3, (float)x1, (float)z0);
			n[0] = 0; n[1] = up ? 1.0f : -1.0f; n[2] = 0;
			colour(mat);
			quad(m);
		}

		// Queue a wall on the side of block column [x0, x1) x [z0, z1); they're merged along their length in flush().
		public void wall(world.Mat mat, double x0, double x1, double z0, double z1, int dir, int y0, int y1) {
			if (y1 <= y0) return;
			double plane = dir == 0 ? x1 : dir == 1 ? x0 : dir == 2 ? z1 : z0;
			double t0 = dir < 2 ? z0 : x0, t1 = dir < 2 ? z1 : x1;
			walls.Add(new Wall { dir = dir, plane = plane, y0 = y0, y1 = y1, mat = mat, t0 = t0, t1 = t1 });
		}

		public void flush(world.MeshArrays m) {
			G.sort(walls, (a, b) => {
				if (a.dir != b.dir) return a.dir < b.dir;
				if (a.plane != b.plane) return a.plane < b.plane;
				if (a.y0 != b.y0) return a.y0 < b.y0;
				if (a.y1 != b.y1) return a.y1 < b.y1;
				if (a.mat != b.mat) return a.mat < b.mat;
				return a.t0 < b.t0;
			});
			for (int i = 0; i < walls.Count;) {
				Wall w = walls[i];
				int j = i + 1;
				while (j < walls.Count && walls[j].dir == w.dir && walls[j].plane == w.plane && walls[j].y0 == w.y0 &&
				       walls[j].y1 == w.y1 && walls[j].mat == w.mat && walls[j].t0 == w.t1) {
					w.t1 = walls[j].t1;
					++j;
				}
				if (w.dir < 2) emitWall(m, w.mat, w.plane, w.plane, w.t0, w.t1, w.dir, w.y0, w.y1);
				else emitWall(m, w.mat, w.t0, w.t1, w.plane, w.plane, w.dir, w.y0, w.y1);
				i = j;
			}
			walls.Clear();
		}

		// Vertical face on the side of a column, from plate y0 up to y1. `dir`: 0 +x, 1 -x, 2 +z, 3 -z. For dir 0 and 1
		// the face is at x1 and x0 respectively (pass the same x twice for a merged wall), likewise z for 2 and 3.
		void emitWall(world.MeshArrays m, world.Mat mat, double x0, double x1, double z0, double z1, int dir, int y0, int y1) {
			colour(mat);
			x0 -= ox; x1 -= ox; z0 -= oz; z1 -= oz;
			float Y0 = (float)(y0 * G.kPlateM), Y1 = (float)(y1 * G.kPlateM);
			n[0] = n[1] = n[2] = 0;
			float u0, u1;
			if (dir < 2) {
				float X = (float)((dir == 0 ? x1 : x0) * world.kCellM);
				float Z0 = (float)(z0 * world.kCellM), Z1 = (float)(z1 * world.kCellM);
				setP(0, X, Y0, Z0); setP(1, X, Y1, Z0); setP(2, X, Y1, Z1); setP(3, X, Y0, Z1);
				n[0] = dir == 0 ? 1.0f : -1.0f;
				u0 = (float)z0;
				u1 = (float)z1;
			} else {
				float Z = (float)((dir == 2 ? z1 : z0) * world.kCellM);
				float X0 = (float)(x0 * world.kCellM), X1 = (float)(x1 * world.kCellM);
				setP(0, X0, Y0, Z); setP(1, X0, Y1, Z); setP(2, X1, Y1, Z); setP(3, X1, Y0, Z);
				n[2] = dir == 2 ? 1.0f : -1.0f;
				u0 = (float)x0;
				u1 = (float)x1;
			}
			setT(0, u0, (float)y0); setT(1, u0, (float)y1); setT(2, u1, (float)y1); setT(3, u1, (float)y0);
			quad(m);
		}
	}
}
