// src/world/Plates.cpp. Generator version 5: continents with open sea between them, and rivers with deltas. See
// docs/ARCHITECTURE.md ("Rivers and seaways").
//
// Continents: sites on a jittered grid 450 km apart each hold a continent, a scatter of islands or open ocean. A
// continent is one to four lobes (stretched ovals turned any way: a body, an arm, a subcontinent) sized to the room
// between it and its neighbours and blended into one; its field rises towards its middle, and noise at several scales
// gives it the rest of its shape: broad swellings, peninsulas and gulfs, bays and headlands, islets. Where two
// continents would meet, a strait parts them (wherever the two highest continents' fields are nearly level, it is
// sea), so every landmass has open water all round and every sea joins every other: a boat can reach any continent.
//
// Rivers drain a coarser network: sites 4 km apart, each flowing to its steepest neighbour down the land's broad shape
// (out of a hollow, to the lowest site a few beyond its rim) until it reaches the sea. Each site counts the sites that
// drain through it; with enough, a river runs from it to the next site down, along a smooth curve with a meander, seen
// through a warp that bends it over hundreds of metres. Rivers are cut to sea level (the world's water is the sea),
// so a boat can sail up any of them; they widen and deepen downstream and lie in a floodplain inside a valley, steeper
// through mountains. A rare hollow with no way out holds a lake. Where a big river reaches the sea it builds a delta:
// a lobe of low, marshy land out into the sea, split by distributaries that run on out to open water.
namespace PolyBrick;

public static partial class world {
	public sealed partial class WorldGen {
		// Rivers (generator version 5): the nearest river or delta channel. Rivers run at sea level, so a boat can go
		// from the sea up any of them.
		public struct River {
			public double bank = 1e9;             // metres from its nearest bank (negative: in the water); 1e9: no river near
			public double width = 0;              // metres across
			public double flowX = 0, flowZ = 0;   // downstream, a unit vector
			public double delta = 0;              // 0..1: how much this is the flat land of a delta
			public double deltaLevel = 0;         // that flat's height (metres)
			public River() {}
		}

		// ---- Continents ----

		// The continent field (metres; above 0 is land), how far from a strait (as plateEdge()), and what water runs
		// down. exact: work it out on the spot, not blended from the grid the terrain uses.
		double plateField(double mx, double mz, out double edgeOut, out double potential, bool exact = false) {
			var nodes = t_nodes ??= PL.newNodes();
			double gx = mx / PL.kNode, gz = mz / PL.kNode;
			long i0 = (long)floor(gx), j0 = (long)floor(gz);
			double tx = gx - i0, tz = gz - j0;
			var k = new PL.Coarse();
			// A lone point (a river's site, say) is worked out exactly rather than from four grid points no one else will use.
			if (exact) k = PL.plateCoarse(s_.seed, s_.landAmount, dropKey_, mx, mz);
			for (int b = 0; b < 2 && !exact; ++b)
				for (int a = 0; a < 2; ++a) {
					long i = i0 + a, j = j0 + b;
					ref PL.CoarseNode n = ref nodes[(int)(((ulong)i & 63) << 6 | ((ulong)j & 63))];
					if (n.gen != dropKey_ || n.i != i || n.j != j) {
						n.gen = dropKey_;
						n.i = i;
						n.j = j;
						n.c = PL.plateCoarse(s_.seed, s_.landAmount, dropKey_, i * PL.kNode, j * PL.kNode);
					}
					double w = (a != 0 ? tx : 1 - tx) * (b != 0 ? tz : 1 - tz);
					k.land += n.c.land * w;
					k.apart += n.c.apart * w;
					k.potential += n.c.potential * w;
				}
			ulong seed = s_.seed;
			double fp = k.land;
			fp += noise.fbm(seed, PL.kCoast5, mx / 5000.0, mz / 5000.0, 3) * 2500.0;   // bays and headlands
			fp += noise.fbm(seed, PL.kIslands5, mx / 500.0, mz / 500.0, 3) * 500.0;    // ragged coasts, islets
			double f = max(min(fp, k.apart), -40000.0);
			edgeOut = min(0.5 * k.apart, 1e6);
			potential = k.potential;
			return f;
		}

		double continentV5(double mx, double mz, out double edge) => plateField(mx, mz, out edge, out _) / PL.kFieldScale;

		// The version's continent field.
		double continentAt(double mx, double mz) {
			// (A region's site: a lone point, so worked out exactly.)
			return s_.generatorVersion >= 5 ? plateField(mx, mz, out _, out _, true) / PL.kFieldScale : continentV4(mx, mz);
		}

		// Version 5: about how far (metres) from the strait between this continent and the next (below 0: in it, and so
		// always open sea); 1e6 where no other continent is near. Older versions: 1e9.
		public double plateEdge(double mx, double mz) {
			if (s_.generatorVersion < 5) return 1e9;
			plateField(mx, mz, out double edge, out _);
			return edge;
		}

		// ---- The drainage network ----

		// A point of the drainage network.
		public sealed class RiverSite {
			public ulong gen = 0;
			public long i = 0, j = 0;
			public double x = 0, z = 0;           // where it is (metres)
			public double p = 0;                  // the potential water runs down
			public double f = 0;                  // the continent field there (above 0: land)
			public double edge = 0;
			public sbyte rawDi = 0, rawDj = 0;    // its steepest neighbour (0, 0: none)
			public sbyte di = 0, dj = 0;          // downstream, once crossings are settled (0, 0: none: the sea, or a hollow)
			public sbyte ui = 0, uj = 0;          // the biggest stream flowing in (0, 0: none)
			public byte known = 0;                // 1: rawDi/rawDj worked out; 2: di/dj too
			public int acc = 0;                   // sites draining through here, itself included (0: not counted yet)
			public void reset() {
				gen = 0; i = j = 0; x = z = p = f = edge = 0;
				rawDi = rawDj = di = dj = ui = uj = 0;
				known = 0;
				acc = 0;
			}
		}

		RiverSite riverSite(long i, long j) {
			var sites = t_riverSites ??= new Dictionary<ulong, RiverSite>();
			ulong key = noise.mix64(dropKey_ ^ noise.mix64((ulong)i ^ noise.mix64((ulong)j + 77)));
			bool fresh = !sites.TryGetValue(key, out RiverSite s);
			if (fresh) sites[key] = s = new RiverSite();
			if (!fresh && s.gen == dropKey_ && s.i == i && s.j == j) return s;
			s.reset();
			s.gen = dropKey_;
			s.i = i;
			s.j = j;
			ulong h = noise.hash(s_.seed, PL.kRiverSite, i, j);
			s.x = (i + 0.2 + 0.6 * noise.unit(h)) * PL.kRiverSpacing;
			s.z = (j + 0.2 + 0.6 * noise.unit(noise.mix64(h))) * PL.kRiverSpacing;
			s.f = plateField(s.x, s.z, out s.edge, out s.p, true);
			return s;
		}

		void riverDown(RiverSite s, bool resolved) {
			if ((s.known & 1) == 0) {
				s.known |= 1;
				if (s.f > 0) {
					// The steepest way down among the eight around; failing that (a hollow), the steepest among the rings
					// beyond: the river cuts through the rim (rivers are cut to sea level anyway), so it always reaches the sea.
					double best = 0;
					for (int ring = 1; ring <= PL.kJump && best == 0; ++ring)
						for (int b = -ring; b <= ring; ++b)
							for (int a = -ring; a <= ring; ++a) {
								if (Math.Max(Math.Abs(a), Math.Abs(b)) != ring) continue;
								RiverSite n = riverSite(s.i + a, s.j + b);
								double d = sqrt((n.x - s.x) * (n.x - s.x) + (n.z - s.z) * (n.z - s.z));
								double slope = (s.p - n.p) / d;
								if (slope > best) {
									best = slope;
									s.rawDi = (sbyte)a;
									s.rawDj = (sbyte)b;
								}
							}
				}
			}
			if (!resolved || (s.known & 2) != 0) return;
			s.known |= 2;
			s.di = s.rawDi;
			s.dj = s.rawDj;
			// Two rivers mustn't cross corner to corner: where this one would cross another, the higher of the two keeps
			// its way and this one goes straight down instead (to the lower of the two sites beside it, if either is lower).
			if (Math.Abs((int)s.di) == 1 && Math.Abs((int)s.dj) == 1) {
				RiverSite a = riverSite(s.i + s.di, s.j);
				RiverSite b = riverSite(s.i, s.j + s.dj);
				riverDown(a, false);
				riverDown(b, false);
				bool aToB = a.rawDi == -s.di && a.rawDj == s.dj, bToA = b.rawDi == s.di && b.rawDj == -s.dj;
				RiverSite other = aToB ? a : bToA ? b : null;
				if (other != null && other.p > s.p) {
					RiverSite lower = a.p < b.p ? a : b;
					if (lower.p < s.p) {
						s.di = (sbyte)(lower.i - s.i);
						s.dj = (sbyte)(lower.j - s.j);
					}
				}
			}
		}

		int riverAcc(long i, long j) {
			{
				RiverSite s0 = riverSite(i, j);
				if (s0.f <= 0) return 0;
				if (s0.acc != 0) return s0.acc;
			}
			// Every site upstream, found from this one out (each before those that flow into it)...
			var stack = new List<(long, long)> { (i, j) };
			var order = new List<(long, long)>();
			bool flowsInto(RiverSite n, long a, long b) {
				if (n.f <= 0) return false;
				riverDown(n, true);
				return n.i + n.di == a && n.j + n.dj == b && (n.di != 0 || n.dj != 0);
			}
			while (stack.Count != 0 && order.Count < 20000) {
				var (a, b) = stack[stack.Count - 1];
				stack.RemoveAt(stack.Count - 1);
				order.Add((a, b));
				for (int db = -PL.kJump; db <= PL.kJump; ++db)
					for (int da = -PL.kJump; da <= PL.kJump; ++da) {
						if (da == 0 && db == 0) continue;
						RiverSite n = riverSite(a + da, b + db);
						if (n.acc == 0 && flowsInto(n, a, b)) stack.Add((n.i, n.j));
					}
			}
			// ...then counted from the top down.
			for (int k = order.Count; k-- > 0;) {
				RiverSite s = riverSite(order[k].Item1, order[k].Item2);
				int acc = 1, biggest = 0;
				for (int db = -PL.kJump; db <= PL.kJump; ++db)
					for (int da = -PL.kJump; da <= PL.kJump; ++da) {
						if (da == 0 && db == 0) continue;
						RiverSite n = riverSite(s.i + da, s.j + db);
						if (!flowsInto(n, s.i, s.j)) continue;
						int up = Math.Max(n.acc, 1);
						acc += up;
						if (up > biggest) {
							biggest = up;
							s.ui = (sbyte)da;
							s.uj = (sbyte)db;
						}
					}
				s.acc = acc;
			}
			return riverSite(i, j).acc;
		}

		// ---- River courses ----

		// A river's course from one site to the next, and its delta.
		public sealed class RiverShape {
			public ulong gen = ~0ul;
			public long i = 0, j = 0;
			public bool river = false;
			public double width = 0, depth = 0;
			public double x0 = 0, z0 = 0, x1 = 0, z1 = 0;   // bounds, valley and delta included
			public int n = 0;                               // points along it (1: a lake in a hollow)
			public double[] px = new double[PL.kRiverPts + PL.kMouthPts], pz = new double[PL.kRiverPts + PL.kMouthPts];
			// The delta: a lobe around (cx, cz), facing (dx, dz) out to sea, about rd across; distributaries through it.
			public bool delta = false;
			public double cx = 0, cz = 0, dx = 0, dz = 0, rd = 0;
			public int nd = 0;
			public double[][] qx = PL.grid(), qz = PL.grid();
			public double dwidth = 0, ddepth = 0;
		}

		RiverShape riverShape(long i, long j) {
			var shapes = t_shapes ??= PL.newShapes();
			int slot = (int)(((ulong)i & 31) << 5 | ((ulong)j & 31));
			RiverShape sh = shapes[slot];
			if (sh.gen == dropKey_ && sh.i == i && sh.j == j) return sh;
			var sites = t_riverSites ??= new Dictionary<ulong, RiverSite>();
			if (sites.Count > PL.kSiteMemo) sites.Clear();
			shapes[slot] = sh = new RiverShape();
			sh.gen = dropKey_;
			sh.i = i;
			sh.j = j;
			int acc = riverAcc(i, j);
			if (acc < PL.kRiverAcc) return sh;
			RiverSite s = riverSite(i, j);
			sh.river = true;
			sh.width = PL.riverWidth(acc);
			sh.depth = PL.riverDepth(sh.width);
			ulong h = noise.hash(s_.seed, PL.kMeander, i, j);
			if (s.di == 0 && s.dj == 0) {
				// A hollow with no way down: the river ends in a lake.
				sh.n = 1;
				sh.px[0] = s.x;
				sh.pz[0] = s.z;
				sh.width = 2 * (120 + 10 * sqrt((double)acc));
				sh.depth = 2.5;
			} else {
				// A smooth curve through the sites (Catmull-Rom: it leaves this site along the line from the biggest stream
				// flowing in, and reaches the next along the line on from here), swung to one side and back for a meander.
				RiverSite d = riverSite(i + s.di, j + s.dj);
				double ux = 2 * s.x - d.x, uz = 2 * s.z - d.z;
				if (s.ui != 0 || s.uj != 0) {
					RiverSite u = riverSite(i + s.ui, j + s.uj);
					ux = u.x;
					uz = u.z;
				}
				double ex = 2 * d.x - s.x, ez = 2 * d.z - s.z;
				if (d.f > 0) {
					RiverSite dm = riverSite(d.i, d.j);
					riverDown(dm, true);
					if (dm.di != 0 || dm.dj != 0) {
						RiverSite e = riverSite(d.i + dm.di, d.j + dm.dj);
						ex = e.x;
						ez = e.z;
					}
				}
				double m0x = 0.5 * (d.x - ux), m0z = 0.5 * (d.z - uz), m1x = 0.5 * (ex - s.x), m1z = 0.5 * (ez - s.z);
				double lx = d.x - s.x, lz = d.z - s.z, len = sqrt(lx * lx + lz * lz);
				double nx = -lz / len, nz = lx / len;
				double amp = min(0.1 * len, 400.0);
				double a1 = noise.unit(h) * 2 - 1, a2 = noise.unit(noise.mix64(h)) * 2 - 1;
				sh.n = PL.kRiverPts;
				for (int k = 0; k < PL.kRiverPts; ++k) {
					double t = (double)k / (PL.kRiverPts - 1), t2 = t * t, t3 = t2 * t;
					double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
					double off = amp * (a1 * sin(PL.kPi * t) + 0.45 * a2 * sin(2 * PL.kPi * t));
					sh.px[k] = h00 * s.x + h10 * m0x + h01 * d.x + h11 * m1x + nx * off;
					sh.pz[k] = h00 * s.z + h10 * m0z + h01 * d.z + h11 * m1z + nz * off;
				}
				// A big river reaching the sea builds a delta where it crosses the coast.
				if (d.f <= 0 && acc >= PL.kDeltaAcc) {
					double fPrev = s.f, ePrev = s.edge;
					for (int k = 1; k < PL.kRiverPts; ++k) {
						double ek = 0;
						double fk = k == PL.kRiverPts - 1 ? d.f : plateField(sh.px[k], sh.pz[k], out ek, out _, true);
						if (k == PL.kRiverPts - 1) ek = d.edge;
						if (fk < 0) {
							double t = fPrev / (fPrev - fk);
							double mx = sh.px[k - 1] + (sh.px[k] - sh.px[k - 1]) * t;
							double mz = sh.pz[k - 1] + (sh.pz[k] - sh.pz[k - 1]) * t;
							double edgeM = ePrev + (ek - ePrev) * t;
							double dx = sh.px[k] - sh.px[k - 1], dz = sh.pz[k] - sh.pz[k - 1];
							double dl = sqrt(dx * dx + dz * dz);
							dx /= dl;
							dz /= dl;
							// Bigger rivers, bigger deltas; never reaching into the seaways.
							double rd = min(1500.0 + 120.0 * sqrt((double)acc), 6000.0, (edgeM - 4000.0) / 1.2);
							if (rd < 900) break;
							sh.delta = true;
							sh.rd = rd;
							sh.dx = dx;
							sh.dz = dz;
							sh.cx = mx + 0.2 * rd * dx;
							sh.cz = mz + 0.2 * rd * dz;
							sh.nd = rd > 3000 ? 4 : 3;
							sh.dwidth = max(6.0, 0.45 * sh.width);
							sh.ddepth = PL.riverDepth(sh.dwidth);
							// Distributaries: from where the river splits, a little inland, fanning out to the lobe's front.
							double spx = mx - 0.5 * rd * dx, spz = mz - 0.5 * rd * dz;
							for (int q = 0; q < sh.nd; ++q) {
								ulong hq = noise.hash(s_.seed, PL.kDistrib, i * 8 + q, j);
								double ang = -0.8 + 1.6 * (q + 0.5) / sh.nd + (noise.unit(hq) - 0.5) * 0.25;
								double ca = cos(ang), sa = sin(ang);
								double r = rd / sqrt((ca / 0.9) * (ca / 0.9) + (sa / 1.1) * (sa / 1.1));
								double fx = dx * ca - dz * sa, fz = dx * sa + dz * ca;
								double ex2 = sh.cx + fx * (1.35 * r + 3000), ez2 = sh.cz + fz * (1.35 * r + 3000);
								double vx = ex2 - spx, vz = ez2 - spz, vl = sqrt(vx * vx + vz * vz);
								double sway = (noise.unit(noise.mix64(hq)) - 0.5) * 0.5 * rd;
								double bx = spx + 0.5 * vx - vz / vl * sway, bz = spz + 0.5 * vz + vx / vl * sway;
								for (int k2 = 0; k2 < PL.kDeltaPts; ++k2) {
									double tq = (double)k2 / (PL.kDeltaPts - 1), uq = 1 - tq;
									sh.qx[q][k2] = uq * uq * spx + 2 * uq * tq * bx + tq * tq * ex2;
									sh.qz[q][k2] = uq * uq * spz + 2 * uq * tq * bz + tq * tq * ez2;
								}
							}
							break;
						}
						fPrev = fk;
						ePrev = ek;
					}
				}
				// A river reaching the sea runs on out across the sea floor a little way, so it opens into water a boat can
				// sail even where its own delta, or a neighbour's, has built land out past where it meets the sea.
				if (d.f <= 0) {
					double tx = sh.px[PL.kRiverPts - 1] - sh.px[PL.kRiverPts - 2], tz = sh.pz[PL.kRiverPts - 1] - sh.pz[PL.kRiverPts - 2];
					double tl = sqrt(tx * tx + tz * tz);
					if (tl > 0) {
						tx /= tl;
						tz /= tl;
						for (int k = 0; k < PL.kMouthPts; ++k) {
							sh.px[PL.kRiverPts + k] = d.x + tx * PL.kMouthStep * (k + 1);
							sh.pz[PL.kRiverPts + k] = d.z + tz * PL.kMouthStep * (k + 1);
						}
						sh.n = PL.kRiverPts + PL.kMouthPts;
					}
				}
			}
			// Bounds: the course, its valley, and the delta.
			double reach = 0.5 * sh.width + PL.kRiverReach;
			sh.x0 = sh.x1 = sh.px[0];
			sh.z0 = sh.z1 = sh.pz[0];
			for (int k = 1; k < sh.n; ++k) {
				sh.x0 = min(sh.x0, sh.px[k]);
				sh.x1 = max(sh.x1, sh.px[k]);
				sh.z0 = min(sh.z0, sh.pz[k]);
				sh.z1 = max(sh.z1, sh.pz[k]);
			}
			sh.x0 -= reach;
			sh.z0 -= reach;
			sh.x1 += reach;
			sh.z1 += reach;
			if (sh.delta) {
				double r = 1.7 * sh.rd + 3000 + sh.dwidth;
				sh.x0 = min(sh.x0, sh.cx - r);
				sh.z0 = min(sh.z0, sh.cz - r);
				sh.x1 = max(sh.x1, sh.cx + r);
				sh.z1 = max(sh.z1, sh.cz + r);
			}
			return sh;
		}

		// The lowest the rivers and their valleys cut the ground at (mx, mz) (metres; 1e9 where none reach), and the
		// river and delta there.
		double carveRivers(double mx, double mz, double edge, double mask, ref River @out) {
			ulong seed = s_.seed;
			// Bends: the course is seen through a warp (gentle enough never to fold, which would pinch the river shut), so
			// it swings to and fro over hundreds of metres, and its banks wander a little.
			double wx = mx + noise.fbm(seed, PL.kRiverWarp, mx / 900.0, mz / 900.0, 2) * 150.0 +
			            noise.fbm(seed, PL.kRiverWarp + 2, mx / 200.0, mz / 200.0, 2) * 18.0;
			double wz = mz + noise.fbm(seed, PL.kRiverWarp + 1, mx / 900.0, mz / 900.0, 2) * 150.0 +
			            noise.fbm(seed, PL.kRiverWarp + 3, mx / 200.0, mz / 200.0, 2) * 18.0;
			long ci = (long)floor(wx / PL.kRiverSpacing);
			long cj = (long)floor(wz / PL.kRiverSpacing);
			double wall = 0.10 + 0.6 * mask;  // valleys are steeper through mountains: gorges
			double cut = 1e9, bestBank = 1e9, deltaS = 0;
			var r = new River();
			for (long j = cj - PL.kJump - 1; j <= cj + PL.kJump + 1; ++j)
				for (long i = ci - PL.kJump - 1; i <= ci + PL.kJump + 1; ++i) {
					RiverShape sh = riverShape(i, j);
					if (!sh.river || wx < sh.x0 || wx > sh.x1 || wz < sh.z0 || wz > sh.z1) continue;
					double d2 = 1e18, tx = 0, tz = 0;
					PL.polylineDistance(sh.px, sh.pz, sh.n, wx, wz, ref d2, ref tx, ref tz);
					double d = sqrt(d2), hw = 0.5 * sh.width;
					cut = min(cut, PL.channelProfile(d, hw, sh.depth, wall));
					if (d - hw < bestBank) {
						bestBank = d - hw;
						r.bank = bestBank;
						r.width = sh.width;
						r.flowX = tx;
						r.flowZ = tz;
					}
					if (!sh.delta) continue;
					// The delta's lobe: low, flat land out into the sea, its front ragged.
					double ox = wx - sh.cx, oz = wz - sh.cz;
					double u = (ox * sh.dx + oz * sh.dz) / (0.9 * sh.rd), v = (oz * sh.dx - ox * sh.dz) / (1.1 * sh.rd);
					double q = sqrt(u * u + v * v) + 0.18 * noise.fbm(seed, PL.kDelta + 1, wx / 900.0, wz / 900.0, 2);
					deltaS = max(deltaS, 1.0 - noise.smoothstep(0.65, 1.0, q));
					for (int k = 0; k < sh.nd; ++k) {
						double e2 = 1e18, ux = 0, uz = 0;
						PL.polylineDistance(sh.qx[k], sh.qz[k], PL.kDeltaPts, wx, wz, ref e2, ref ux, ref uz);
						double dd = sqrt(e2), dhw = 0.5 * sh.dwidth;
						cut = min(cut, PL.channelProfile(dd, dhw, sh.ddepth, wall));
						if (dd - dhw < bestBank) {
							bestBank = dd - dhw;
							r.bank = bestBank;
							r.width = sh.dwidth;
							r.flowX = ux;
							r.flowZ = uz;
						}
					}
				}
			// Never in the seaways.
			deltaS *= noise.smoothstep(1000.0, 5000.0, edge);
			if (deltaS > 0) {
				r.delta = deltaS;
				r.deltaLevel = 0.2 + 0.45 * noise.fbm(seed, PL.kDelta, mx / 350.0, mz / 350.0, 2);
			}
			@out = r;
			return cut;
		}

		public River river(double mx, double mz) {
			var r = new River();
			if (s_.generatorVersion < 5) return r;
			elevationM(mx, mz, out _, out double mask, out double edge);
			carveRivers(mx, mz, edge, mask, ref r);
			return r;
		}

		[ThreadStatic] static PL.CoarseNode[] t_nodes;
		// Sites already worked out, per thread (terrain is generated on worker threads). Cleared now and then (as the C++
		// is: a site a caller still holds stays good).
		[ThreadStatic] static Dictionary<ulong, RiverSite> t_riverSites;
		// Courses already worked out, per thread: a column looks at the 49 sites around it, its neighbours at the same
		// ones. A course's slot comes from where its site is on the grid (32 x 32), so those 49 never push each other out.
		[ThreadStatic] static RiverShape[] t_shapes;
	}

	static class PL {
		// Salts: distinct from WorldGen's (which stop at 3437).
		public const ulong kPlateSite = 3535, kPlateWarp = 3636 /* to 3639 */, kPlateKind = 3737, kShape = 3838, kShape2 = 3939,
			kCoast5 = 4040, kIslands5 = 4141, kDrain = 4242, kRiverSite = 4343, kMeander = 4444, kDelta = 4545 /* to 4547 */,
			kRiverWarp = 4646 /* and 4647 */, kDistrib = 4747, kOceanFloor = 4848;

		public const double kPlateSpacing = 450000;  // metres between continent sites
		public const double kSeaway = 24000;         // the field difference that makes a strait between two continents (metres:
		                                             // the strait is about this wide where they would otherwise meet)
		public const double kFieldScale = 40000;     // the continent value is the field over this (v4's scale)
		public const int kMaxLobes = 6;

		public const double kRiverSpacing = 4000;    // metres between river sites
		public const int kRiverAcc = 4;              // sites draining through a site before a river runs from it
		public const int kJump = 3;                  // how far (in sites) a river looks for a way out of a hollow
		public const int kDeltaAcc = 30;             // ...and before it builds a delta at the sea
		public const double kRiverReach = 2500;      // how far beyond its bank a river's valley can reach (metres)
		public const int kRiverPts = 13;             // points along a river from one site to the next
		public const int kMouthPts = 4;              // and on out to sea from its mouth
		public const double kMouthStep = 1500;       // (metres apart)
		public const int kDeltaPts = 9;
		public const int kMaxDistrib = 4;
		public const int kSiteMemo = 40000;

		public const double kPi = 3.141592653589793;

		public static double riverWidth(int acc) => min(140.0, 7.0 * sqrt((double)acc / kRiverAcc));
		public static double riverDepth(double width) => 1.5 + width / 25.0;

		// The height a river cuts to, by distance d from its middle: a rounded channel below sea level, a gently rising
		// floodplain beside it, then the valley's walls.
		public static double channelProfile(double d, double hw, double depth, double wall) {
			double bank = d - hw;
			if (bank < 0) {
				double k = d / hw;
				return 0.3 - (depth + 0.3) * (1 - k * k);
			}
			double flood = 8 * hw + 60;
			if (bank < flood) return 0.3 + 0.004 * bank;
			return 0.3 + 0.004 * flood + wall * (bank - flood);
		}

		// The squared distance from (x, z) to a polyline, and the direction of its nearest piece.
		public static void polylineDistance(double[] px, double[] pz, int n, double x, double z, ref double best, ref double tx, ref double tz) {
			if (n == 1) {
				double d2 = (x - px[0]) * (x - px[0]) + (z - pz[0]) * (z - pz[0]);
				if (d2 < best) best = d2;
				return;
			}
			for (int k = 0; k + 1 < n; ++k) {
				double ax = px[k], az = pz[k], bx = px[k + 1] - ax, bz = pz[k + 1] - az;
				double len2 = bx * bx + bz * bz;
				double t = len2 > 0 ? ((x - ax) * bx + (z - az) * bz) / len2 : 0;
				t = clamp(t, 0.0, 1.0);
				double dx = x - (ax + bx * t), dz = z - (az + bz * t);
				double d2 = dx * dx + dz * dz;
				if (d2 < best) {
					best = d2;
					double len = sqrt(len2);
					if (len > 0) {
						tx = bx / len;
						tz = bz / len;
					}
				}
			}
		}

		public static double[][] grid() {
			var g = new double[kMaxDistrib][];
			for (int q = 0; q < kMaxDistrib; ++q) g[q] = new double[kDeltaPts];
			return g;
		}
		public static WorldGen.RiverShape[] newShapes() {
			var s = new WorldGen.RiverShape[1024];
			for (int i = 0; i < s.Length; ++i) s[i] = new WorldGen.RiverShape();
			return s;
		}

		// A continent's site and its lobes, worked out once per thread and kept: a column looks at the 25 sites around
		// it, its neighbours at the same ones. A site's slot comes from where it is on the grid (8 x 8), so those 25 never
		// collide.
		public struct Lobe {
			public double x, z, ct, st, stretch, rad;
		}
		public sealed class ContinentSite {
			public ulong gen = ~0ul;
			public long i = 0, j = 0;
			public double x = 0, z = 0, reach = 0;
			public int lobes = 0;
			public Lobe[] lobe = new Lobe[kMaxLobes];
			public void reset() {
				gen = ~0ul; i = j = 0; x = z = reach = 0; lobes = 0;
				Array.Clear(lobe);
			}
		}
		[ThreadStatic] static ContinentSite[] t_continents;

		// The continent's own height field at (x, z) (metres: how far in from its rim, roughly): its lobes blended by a
		// smooth maximum, so they merge without a crease.
		static double continentCore(ContinentSite c, double x, double z) {
			double core = -1e9;
			for (int l = 0; l < c.lobes; ++l) {
				Lobe L = c.lobe[l];
				double dx = x - L.x, dz = z - L.z;
				double pu = (dx * L.ct + dz * L.st) / L.stretch, pv = (dz * L.ct - dx * L.st) * L.stretch;
				double g = L.rad - sqrt(pu * pu + pv * pv);
				double k = 25000.0, hk = max(k - fabs(core - g), 0.0) / k;
				core = max(core, g) + hk * hk * k * 0.25;
			}
			return core;
		}

		// The broad part of the continent field at (mx, mz): it changes only over kilometres, so it is worked out on a
		// grid (kNode apart) and blended between, leaving only the fine detail of the coasts to work out column by column.
		public struct Coarse {
			public double land;       // the highest continent, roughened broadly (metres)
			public double apart;      // how far apart the two highest continents are, less a strait's worth (below 0: the strait)
			public double potential;  // what water runs down
		}
		public const double kNode = 64;

		public static Coarse plateCoarse(ulong seed, float landAmount, ulong gen, double mx, double mz) {
			// Continents are seen through a broad warp (gentle enough never to fold), so even their lobes aren't true ovals.
			double wx = mx + noise.fbm(seed, kPlateWarp, mx / 200000.0, mz / 200000.0, 3) * 40000.0 +
			            noise.fbm(seed, kPlateWarp + 2, mx / 60000.0, mz / 60000.0, 2) * 7000.0;
			double wz = mz + noise.fbm(seed, kPlateWarp + 1, mx / 200000.0, mz / 200000.0, 3) * 40000.0 +
			            noise.fbm(seed, kPlateWarp + 3, mx / 60000.0, mz / 60000.0, 2) * 7000.0;
			long ci = (long)floor(wx / kPlateSpacing);
			long cj = (long)floor(wz / kPlateSpacing);
			// Each site on a jittered grid holds a continent, a scatter of islands or open ocean. A continent is one to four
			// lobes, each a stretched oval turned any way (a body, an arm, a subcontinent); islands are a handful of small
			// ones. The world's land setting makes open ocean rarer or commoner and every landmass bigger or smaller.
			double land = (double)landAmount - 0.5;
			double oceanShare = clamp(0.2 - land * 0.3, 0.03, 0.6), islandShare = 0.15;
			double grow = 1.0 + land * 0.8;
			double f1 = -1e9, f2 = -1e9;  // the two highest continents here
			var conts = t_continents ??= Enumerable.Range(0, 64).Select(_ => new ContinentSite()).ToArray();
			for (long j = cj - 2; j <= cj + 2; ++j)
				for (long i = ci - 2; i <= ci + 2; ++i) {
					ContinentSite c = conts[(int)(((ulong)i & 7) << 3 | ((ulong)j & 7))];
					if (c.gen != gen || c.i != i || c.j != j) {
						c.reset();
						c.gen = gen;
						c.i = i;
						c.j = j;
						ulong h = noise.hash(seed, kPlateSite, i, j);
						c.x = (i + 0.15 + 0.7 * noise.unit(h)) * kPlateSpacing;
						c.z = (j + 0.15 + 0.7 * noise.unit(noise.mix64(h))) * kPlateSpacing;
						double kind = noise.unit(noise.hash(seed, kPlateKind, i, j));
						if (kind >= oceanShare) {
							// The room it has: all the way to an ocean site, most of the way to another landmass's.
							double room = 1e9;
							for (int b = -1; b <= 1; ++b)
								for (int a = -1; a <= 1; ++a) {
									if (a == 0 && b == 0) continue;
									ulong hn = noise.hash(seed, kPlateSite, i + a, j + b);
									double nx = (i + a + 0.15 + 0.7 * noise.unit(hn)) * kPlateSpacing;
									double nz = (j + b + 0.15 + 0.7 * noise.unit(noise.mix64(hn))) * kPlateSpacing;
									bool sea = noise.unit(noise.hash(seed, kPlateKind, i + a, j + b)) < oceanShare;
									room = min(room, sqrt((nx - c.x) * (nx - c.x) + (nz - c.z) * (nz - c.z)) * (sea ? 1.0 : 0.72));
								}
							bool islands = kind < oceanShare + islandShare;
							c.lobes = islands ? 3 + (int)(h >> 40 & 3) : 1 + (int)(h >> 40 & 1) + (int)(h >> 44 & 1) + (int)(h >> 48 & 1);
							for (int l = 0; l < c.lobes; ++l) {
								ulong hl = noise.mix64(h + 101 + (ulong)l * 17);
								double r(ulong k) => noise.unit(noise.mix64(hl + k));
								ref Lobe L = ref c.lobe[l];
								double ang = r(0) * 2 * kPi;
								double dist = r(1) * (islands ? 0.6 : l == 0 ? 0.15 : 0.6) * room;
								L.x = c.x + cos(ang) * dist;
								L.z = c.z + sin(ang) * dist;
								L.stretch = 1.0 + 0.8 * r(3);
								double th = r(4) * kPi;
								L.ct = cos(th);
								L.st = sin(th);
								L.rad = (islands ? 0.06 + 0.12 * r(2) : l == 0 ? 0.6 + 0.3 * r(2) : 0.35 + 0.3 * r(2)) * room * grow;
								L.rad = min(L.rad, max(0.9 * room * grow - dist, 0.0) / L.stretch);
								c.reach = max(c.reach, dist + L.rad * L.stretch);
							}
						}
					}
					if (c.lobes == 0) continue;
					double core = continentCore(c, wx, wz);
					if (core > f1) {
						f2 = f1;
						f1 = core;
					} else if (core > f2) {
						f2 = core;
					}
				}
			var @out = new Coarse();
			// The land: the highest continent, its shape roughened by noise: broad swellings, peninsulas and gulfs.
			double broad = noise.fbm(seed, kShape, mx / 180000.0, mz / 180000.0, 4) * 130000.0;
			double lobes = noise.fbm(seed, kShape2, mx / 35000.0, mz / 35000.0, 3) * 32000.0;
			@out.land = max(f1, -200000.0) + broad + lobes;
			// Where two continents would meet, a strait parts them, wandering a little: so every continent has open sea all
			// round, and every sea joins every other. (Its middle, where the two are level, is always sea.)
			@out.apart = min(f1 - f2, 1e7) - kSeaway + noise.fbm(seed, kShape2 + 1, mx / 40000.0, mz / 40000.0, 3) * 14000.0 +
			             noise.fbm(seed, kShape2 + 2, mx / 9000.0, mz / 9000.0, 2) * 4000.0;
			// Water runs down the land's broad shape, from the high middles to the coasts (and wobbles).
			@out.potential = max(f1, -200000.0) + broad + 0.5 * lobes + noise.fbm(seed, kDrain, mx / 30000.0, mz / 30000.0, 3) * 6000.0;
			return @out;
		}

		public struct CoarseNode {
			public ulong gen;
			public long i, j;
			public Coarse c;
		}
		public static CoarseNode[] newNodes() {
			var n = new CoarseNode[4096];
			for (int k = 0; k < n.Length; ++k) n[k].gen = ~0ul;
			return n;
		}
	}
}
