// A vessel: a hull the player built from bricks, launched to float as one rigid body. Its parts sit in a lattice of
// their own that floats, pitches and rolls on the water, so building on a boat works as building anywhere else.
//
// The hull is worked out from its parts in cells of a stud by a plate by a stud (rebuild()):
//   - every cell's share of solid parts displaces water and carries weight (by the parts' materials and mass);
//   - empty cells walled in on their own layer are the hull's insides: dry, they displace water too. Water gets in
//     where it can reach them from outside below the waterline (a hole, or the gunwale dipping under), filling them
//     over a few seconds and draining again when it can run out. A swamped wooden boat still floats, low;
//   - the faces open to the water outside take the water's drag, so a long hull runs straight and resists going
//     sideways, and a short, wide one turns on the spot.
// The rudder steers (and says which way is forward), oars row, sails catch the wind, an anchor holds. Weight aboard
// (the player, stations) heels it. It rests on the ground and on built things in the shallows.
//
// No rendering, no input: the world (or a test) hands it a VesselEnv and steps it.
// Port of src/survival/Vessel.hpp/.cpp. A 3x3 matrix (double[3][3]) is a double[9], row by row.
namespace PolyBrick;

public static partial class survival {
	// ---- Small rigid-body maths ----------------------------------------------------------------------------------------
	public struct Quat {
		public double w = 1, x = 0, y = 0, z = 0;
		public Quat() {}
		public Quat(double w, double x, double y, double z) { this.w = w; this.x = x; this.y = y; this.z = z; }
	}
	public static Quat quatMul(Quat a, Quat b) =>
		new Quat(a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		         a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w);
	public static Quat quatNormalize(Quat q) {
		double l = G.sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
		if (l < 1e-12) return new Quat();
		return new Quat(q.w / l, q.x / l, q.y / l, q.z / l);
	}
	public static Quat quatAxisAngle(DVec3 axis, double a) {  // axis must be a unit vector
		double s = G.sin(a / 2);
		return new Quat(G.cos(a / 2), axis.x * s, axis.y * s, axis.z * s);
	}
	public static DVec3 quatRotate(Quat q, DVec3 v) {
		var u = new DVec3(q.x, q.y, q.z);
		DVec3 t = VesselL.mul(VesselL.cross(u, v), 2);
		return VesselL.add(VesselL.add(v, VesselL.mul(t, q.w)), VesselL.cross(u, t));
	}
	public static DVec3 quatUnrotate(Quat q, DVec3 v) => quatRotate(new Quat(q.w, -q.x, -q.y, -q.z), v);  // the inverse turn
	public static double quatYaw(Quat q) {  // the turn about +y of where +z points, radians (0 = +z)
		DVec3 f = quatRotate(q, new DVec3(0, 0, 1));
		return G.atan2(f.x, f.z);
	}

	// ---- The world around a vessel -------------------------------------------------------------------------------------
	public abstract class VesselEnv {
		// Once a frame, for the vessel's middle: the swell's strength there (Waves::waveScale; 0 where there's no open
		// water) and the current (metres per second).
		public abstract void water(double x, double z, ref float swell, ref DVec3 current);
		// The water's surface (metres above sea level) at (x, z) and world time t, for that swell strength.
		public abstract double surface(double x, double z, double t, float swell);
		// The top of whatever is solid under (x, z), at or below `nearY` + 0.5 m: the ground, or something built on it.
		public abstract double ground(double x, double z, double nearY);
		// Is something built (not the vessel itself) in the way at this point? For running into docks and walls.
		public abstract bool blocked(DVec3 p);
		public abstract DVec3 wind(double t);  // metres per second, level
	}

	// Someone or something aboard that isn't part of the hull: their weight presses where they stand.
	public struct VesselLoad {
		public DVec3 pos;  // world metres
		public double kg = 0;
		public VesselLoad() {}
		public VesselLoad(DVec3 pos, double kg) { this.pos = pos; this.kg = kg; }
	}

	// Something carried in the vessel's lattice that isn't a part (a station): its weight, and the space it fills.
	public struct VesselExtra {
		public TickBox box;  // the vessel's ticks
		public double kg = 0;
		public VesselExtra() {}
		public VesselExtra(TickBox box, double kg) { this.box = box; this.kg = kg; }
	}

	// What the one at the helm asks for.
	public struct Helm {
		public float rudder = 0;     // -1 hard to port (turn left) .. 1 hard to starboard (turn right)
		public float row = 0;        // -1 backing water .. 1 pulling
		public bool sails = false;   // set (or furled)
		public Helm() {}
	}

	public struct VesselStats {
		public double massKg = 0;
		public double displacementKg = 0;  // what it could float, dry, before going under
		public int oars = 0, sails = 0, rudders = 0, anchors = 0;
		public double sailArea = 0;        // square metres
		public VesselStats() {}
	}

	public sealed class Vessel {
		public const double kWaterDensity = 1000, kAirDensity = 1.2, kGravity = 9.81;
		public const double kRowForce = 800;        // newtons: one person rowing hard (a little more than real)
		public const double kRudderTurn = 0.6;      // radians: the blade's angle at full tiller
		public const double kOarReach = 1.6;        // metres: an oarlock this high over the water still reaches it
		public const double kCellWidthM = kStudM, kCellHeightM = kPlateM;

		public Vessel(PartLibrary lib) {
			scene_ = new Scene(lib);
			scene_.groundEnabled = false;
		}

		public uint id = 0;
		public Scene scene() => scene_;

		// Where the lattice's origin is (world metres) and how it's turned; how fast the centre of mass moves (m/s) and
		// the spin (radians per second, world axes).
		public DVec3 pos;
		public Quat rot = new Quat();
		public DVec3 vel, spin;
		public Helm helm = new Helm();
		// A dropped anchor lies at anchorAt (world metres); the line runs from the anchor part to it.
		public bool anchored = false;
		public DVec3 anchorAt;

		// Stations and the like carried aboard; call rebuild() after.
		public void setExtras(List<VesselExtra> extras) { extras_ = extras; }

		// ---- Frames ----
		public DVec3 toWorld(DVec3 l) => VesselL.add(pos, quatRotate(rot, l));
		public DVec3 toLocal(DVec3 w) => quatUnrotate(rot, VesselL.sub(w, pos));
		public DVec3 dirToWorld(DVec3 d) => quatRotate(rot, d);
		public DVec3 dirToLocal(DVec3 d) => quatUnrotate(rot, d);
		public DVec3 ticksToWorld(DVec3 ticks) => toWorld(new DVec3(ticks.x * kTickM, ticks.y * kTickM, ticks.z * kTickM));
		public DVec3 worldToTicks(DVec3 w) => VesselL.mul(toLocal(w), 1.0 / kTickM);
		// How fast a point fixed to the vessel moves (world metres in, m/s out).
		public DVec3 velocityAt(DVec3 w) => VesselL.add(vel, VesselL.cross(spin, VesselL.sub(w, toWorld(com_))));

		// ---- What it's like ----
		public VesselStats stats() => stats_;
		public TickBox bounds() => bounds_;           // its parts and extras, in its own ticks
		public DVec3 centreOfMass() => com_;          // its own metres
		public DVec3 middle() =>                      // world metres: the middle of its bounds
			toWorld(new DVec3((bounds_.min.x + bounds_.max.x) * 0.5 * kTickM, (bounds_.min.y + bounds_.max.y) * 0.5 * kTickM,
			                  (bounds_.min.z + bounds_.max.z) * 0.5 * kTickM));
		public double radius() => radius_;            // metres from middle() to the furthest corner
		public DVec3 forwardLocal() => forward_;      // the bow's way in its own frame (from the rudder)
		public DVec3 forward() => dirToWorld(forward_);
		public double heading() {                     // radians, as Walker::yaw: 0 is +z
			DVec3 f = forward();
			return G.atan2(f.x, f.z);
		}
		public double speed() => VesselL.dot(vel, forward());  // along forward(), m/s (negative going astern)
		public float flooded() {                      // 0 dry .. 1 the insides full of water
			if (totalAir_ <= 0) return 0;
			double w = 0;
			foreach (HullCell c in cells_)
				if (c.air >= 0) w += c.airVol * fill_[c.air];
			return (float)(w / totalAir_);
		}
		public bool aground() => aground_;
		public bool capsized() => dirToWorld(new DVec3(0, 1, 0)).y < 0.25;  // lying on its side or upside down
		public double submergedShare() => submerged_;  // 0 out of the water .. 1 under it
		// Sets it upright again (keeping its heading), still: after a capsize.
		public void right() {
			DVec3 comW = toWorld(com_);
			double localYaw = G.atan2(forward_.x, forward_.z);
			rot = quatAxisAngle(new DVec3(0, 1, 0), heading() - localYaw);
			if (capsized()) rot = quatAxisAngle(new DVec3(0, 1, 0), -localYaw);
			pos = VesselL.sub(comW, quatRotate(rot, com_));
			vel = spin = new DVec3();
		}
		// The anchor part's line, world metres (where it leaves the boat), if it has one.
		public bool hawse(ref DVec3 @out) {
			double rope = 0;
			return hawse(ref @out, ref rope);
		}
		public bool hawse(ref DVec3 @out, ref double ropeM) {
			if (!hasAnchor_) return false;
			@out = toWorld(anchorHawse_);
			ropeM = anchorRope_;
			return true;
		}
		// The tops of its insides, column by column (its own ticks; each box is flat, min.y == max.y): where its parts wall
		// in a space, whatever stands in it. The renderer keeps the sea's surface out of them.
		public List<TickBox> insideTops() => lids_;
		// Goes up by one each time rebuild() works it out again.
		public uint revision() => revision_;
		// How full each of its enclosed spaces is (0..1), for saving; setting it back needs the same hull.
		public List<float> fill() => fill_;
		public void setFill(IReadOnlyList<float> f) {
			if (f.Count == fill_.Count) {
				var copy = new List<float>(f);
				fill_.Clear();
				fill_.AddRange(copy);
			}
		}

		// Works the hull out again from its parts and extras: call after anything aboard changes.
		public void rebuild() {
			PartLibrary lib = scene_.library();
			stats_ = new VesselStats();
			cols_.Clear();
			cells_.Clear();
			faces_.Clear();
			oars_.Clear();
			sails_.Clear();
			fill_.Clear();
			fillTarget_.Clear();
			totalAir_ = 0;
			hasRudder_ = hasAnchor_ = false;
			forward_ = new DVec3(0, 0, 1);
			invMass_ = 0;
			// Bounds of everything aboard.
			bool any = false;
			TickBox b = new TickBox();
			void grow(TickBox t) {
				if (!any) b = t;
				b.min = new IVec3(G.min(b.min.x, t.min.x), G.min(b.min.y, t.min.y), G.min(b.min.z, t.min.z));
				b.max = new IVec3(G.max(b.max.x, t.max.x), G.max(b.max.y, t.max.y), G.max(b.max.z, t.max.z));
				any = true;
			}
			foreach (PartInstance p in scene_.parts()) grow(scene_.worldBounds(p));
			foreach (VesselExtra e in extras_) grow(e.box);
			bounds_ = b;
			if (!any) {
				nx_ = ny_ = nz_ = 0;
				kind_ = new byte[0];
				airOf_ = new int[0];
				return;
			}
			// The grid: whole cells round the bounds, one more each way.
			gridMin_ = new IVec3(floorDiv(b.min.x, kTicksPerStud) - 1, floorDiv(b.min.y, kTicksPerPlate) - 1, floorDiv(b.min.z, kTicksPerStud) - 1);
			var gridMax = new IVec3(floorDiv(b.max.x + kTicksPerStud - 1, kTicksPerStud) + 1,
			                        floorDiv(b.max.y + kTicksPerPlate - 1, kTicksPerPlate) + 1,
			                        floorDiv(b.max.z + kTicksPerStud - 1, kTicksPerStud) + 1);
			nx_ = (int)(gridMax.x - gridMin_.x);
			ny_ = (int)(gridMax.y - gridMin_.y);
			nz_ = (int)(gridMax.z - gridMin_.z);
			int n = nx_ * ny_ * nz_;
			var cover = new float[n];
			var partCover = new float[n];
			var massOf = new double[n];
			void spread(TickBox box, double kg, double perTick, bool part) {
				for (long cy = floorDiv(box.min.y, kTicksPerPlate); cy * kTicksPerPlate < box.max.y; ++cy)
					for (long cz = floorDiv(box.min.z, kTicksPerStud); cz * kTicksPerStud < box.max.z; ++cz)
						for (long cx = floorDiv(box.min.x, kTicksPerStud); cx * kTicksPerStud < box.max.x; ++cx) {
							long ox = G.min(box.max.x, (cx + 1) * kTicksPerStud) - G.max(box.min.x, cx * kTicksPerStud);
							long oy = G.min(box.max.y, (cy + 1) * kTicksPerPlate) - G.max(box.min.y, cy * kTicksPerPlate);
							long oz = G.min(box.max.z, (cz + 1) * kTicksPerStud) - G.max(box.min.z, cz * kTicksPerStud);
							if (ox <= 0 || oy <= 0 || oz <= 0) continue;
							int i = gridIndex((int)(cx - gridMin_.x), (int)(cy - gridMin_.y), (int)(cz - gridMin_.z));
							double ticks = (double)(ox * oy * oz);
							cover[i] += (float)(ticks / (double)VesselL.kCellTicks);
							if (part) partCover[i] += (float)(ticks / (double)VesselL.kCellTicks);
							massOf[i] += kg * ticks * perTick;
						}
			}
			foreach (PartInstance p in scene_.parts()) {
				PartDef d = lib.part(p.def);
				double density = p.material < lib.materialCount() ? lib.material(p.material).density : 1.0;
				double kg = d.massGrams / 1000.0 * kWorldScale * kWorldScale * kWorldScale * density / 1.05;
				double ticks = 0;
				foreach (TickBox s in d.solids) {
					IVec3 sz = s.size();
					ticks += (double)(sz.x * sz.y * sz.z);
				}
				if (ticks <= 0) continue;
				foreach (TickBox s in d.solids) spread(place(s, p.rot, p.pos), kg, 1.0 / ticks, true);
				stats_.massKg += kg;
				// What it does.
				PartFunction f = d.function;
				if (f.kind == "rudder" && !hasRudder_ && p.rot.upright()) {
					hasRudder_ = true;
					forward_ = VesselL.ivec(p.rot.apply(new IVec3(0, 0, 1)));
					rudderSide_ = VesselL.ivec(p.rot.apply(new IVec3(1, 0, 0)));
					rudderTop_ = VesselL.partPointM(p, f.a);
					rudderBottom_ = VesselL.partPointM(p, f.b);
					rudderArea_ = f.area;
				} else if (f.kind == "oar") {
					oars_.Add(new Oar { pivot = VesselL.partPointM(p, f.a), blade = VesselL.partPointM(p, f.b), side = 0 });
				} else if (f.kind == "sail") {
					sails_.Add(new Sail { centre = VesselL.partPointM(p, f.a), area = f.area });
					stats_.sailArea += f.area;
				} else if (f.kind == "anchor" && !hasAnchor_) {
					hasAnchor_ = true;
					anchorHawse_ = VesselL.partPointM(p, f.a);
					anchorRope_ = f.length;
				}
				if (f.kind == "rudder") ++stats_.rudders;
				if (f.kind == "anchor") ++stats_.anchors;
			}
			foreach (VesselExtra e in extras_) {
				IVec3 sz = e.box.size();
				double ticks = (double)(sz.x * sz.y * sz.z);
				if (ticks <= 0) continue;
				spread(e.box, e.kg, 1.0 / ticks, false);
				stats_.massKg += e.kg;
			}
			stats_.oars = oars_.Count;
			stats_.sails = sails_.Count;

			// Solid cells, then on each layer the empty cells walled in on it (the hull's insides).
			kind_ = new byte[n];
			for (int i = 0; i < n; ++i) {
				cover[i] = G.min(cover[i], 1.0f);
				if (cover[i] >= 0.5f) kind_[i] = 1;
			}
			var reached = new byte[nx_ * nz_];
			var stack = new List<int>();
			for (int j = 0; j < ny_; ++j) {
				Array.Clear(reached, 0, reached.Length);
				stack.Clear();
				for (int k = 0; k < nz_; ++k)
					for (int i = 0; i < nx_; ++i)
						if ((i == 0 || k == 0 || i == nx_ - 1 || k == nz_ - 1) && kind_[gridIndex(i, j, k)] != 1) {
							reached[k * nx_ + i] = 1;
							stack.Add(k * nx_ + i);
						}
				while (stack.Count != 0) {
					int c = stack[stack.Count - 1];
					stack.RemoveAt(stack.Count - 1);
					int i = c % nx_, k = c / nx_;
					int[,] nb = { { i + 1, k }, { i - 1, k }, { i, k + 1 }, { i, k - 1 } };
					for (int q = 0; q < 4; ++q) {
						int q0 = nb[q, 0], q1 = nb[q, 1];
						if (q0 < 0 || q1 < 0 || q0 >= nx_ || q1 >= nz_) continue;
						int qc = q1 * nx_ + q0;
						if (reached[qc] != 0 || kind_[gridIndex(q0, j, q1)] == 1) continue;
						reached[qc] = 1;
						stack.Add(qc);
					}
				}
				for (int k = 0; k < nz_; ++k)
					for (int i = 0; i < nx_; ++i) {
						int g = gridIndex(i, j, k);
						if (kind_[g] == 0 && reached[k * nx_ + i] == 0) kind_[g] = 2;
					}
			}
			// The insides as the parts alone wall them in (whatever stands inside), and the top of them in each column: where
			// the sea's surface mustn't be drawn.
			lids_.Clear();
			{
				var top = new int[nx_ * nz_];
				for (int i = 0; i < top.Length; ++i) top[i] = -1;
				for (int j = 0; j < ny_; ++j) {
					Array.Clear(reached, 0, reached.Length);
					stack.Clear();
					bool open(int i, int k) => partCover[gridIndex(i, j, k)] < 0.5f;
					for (int k = 0; k < nz_; ++k)
						for (int i = 0; i < nx_; ++i)
							if ((i == 0 || k == 0 || i == nx_ - 1 || k == nz_ - 1) && open(i, k)) {
								reached[k * nx_ + i] = 1;
								stack.Add(k * nx_ + i);
							}
					while (stack.Count != 0) {
						int c = stack[stack.Count - 1];
						stack.RemoveAt(stack.Count - 1);
						int i = c % nx_, k = c / nx_;
						int[,] nb = { { i + 1, k }, { i - 1, k }, { i, k + 1 }, { i, k - 1 } };
						for (int q = 0; q < 4; ++q) {
							int q0 = nb[q, 0], q1 = nb[q, 1];
							if (q0 < 0 || q1 < 0 || q0 >= nx_ || q1 >= nz_) continue;
							int qc = q1 * nx_ + q0;
							if (reached[qc] != 0 || !open(q0, q1)) continue;
							reached[qc] = 1;
							stack.Add(qc);
						}
					}
					for (int k = 0; k < nz_; ++k)
						for (int i = 0; i < nx_; ++i)
							if (open(i, k) && reached[k * nx_ + i] == 0) top[k * nx_ + i] = j;
				}
				for (int k = 0; k < nz_; ++k)
					for (int i = 0; i < nx_; ++i) {
						int j = top[k * nx_ + i];
						if (j >= 0) {
							long y = (gridMin_.y + j + 1) * kTicksPerPlate;
							lids_.Add(new TickBox(new IVec3((gridMin_.x + i) * kTicksPerStud, y, (gridMin_.z + k) * kTicksPerStud),
							                      new IVec3((gridMin_.x + i + 1) * kTicksPerStud, y, (gridMin_.z + k + 1) * kTicksPerStud)));
						}
					}
			}
			++revision_;
			airOf_ = new int[n];
			for (int i = 0; i < n; ++i) airOf_[i] = -1;
			DVec3 centre(int i, int j, int k) =>
				new DVec3(((double)(gridMin_.x + i) + 0.5) * kCellWidthM, ((double)(gridMin_.y + j) + 0.5) * kCellHeightM,
				          ((double)(gridMin_.z + k) + 0.5) * kCellWidthM);
			// Columns of cells that weigh or float something, lowest first.
			for (int k = 0; k < nz_; ++k)
				for (int i = 0; i < nx_; ++i) {
					var col = new Column();
					DVec3 c0 = centre(i, 0, k);
					col.x = c0.x;
					col.z = c0.z;
					col.gi = i;
					col.gk = k;
					col.first = cells_.Count;
					for (int j = 0; j < ny_; ++j) {
						int g = gridIndex(i, j, k);
						if (cover[g] <= 0.001f && kind_[g] != 2) continue;
						var hc = new HullCell();
						hc.y = centre(i, j, k).y;
						hc.solidVol = (float)(cover[g] * VesselL.kCellVolume);
						if (kind_[g] == 2) {
							hc.airVol = (float)((1.0 - cover[g]) * VesselL.kCellVolume);
							hc.air = fill_.Count;
							airOf_[g] = hc.air;
							fill_.Add(0);
							fillTarget_.Add(0);
							totalAir_ += hc.airVol;
						}
						if (!col.hasBottom && cover[g] >= 0.25f) {
							col.hasBottom = true;
							col.bottom = hc.y - kCellHeightM / 2;
						}
						cells_.Add(hc);
						stats_.displacementKg += (hc.solidVol + hc.airVol) * kWaterDensity;
					}
					col.count = cells_.Count - col.first;
					if (col.count > 0) cols_.Add(col);
				}
			// Faces open to the water outside.
			for (int j = 0; j < ny_; ++j)
				for (int k = 0; k < nz_; ++k)
					for (int i = 0; i < nx_; ++i) {
						if (kind_[gridIndex(i, j, k)] != 1) continue;
						for (int di = 0; di < 6; ++di) {
							int d0 = VesselL.kDirs[di, 0], d1 = VesselL.kDirs[di, 1], d2 = VesselL.kDirs[di, 2];
							int a = i + d0, bj = j + d1, c = k + d2;
							if (a < 0 || bj < 0 || c < 0 || a >= nx_ || bj >= ny_ || c >= nz_) continue;
							if (kind_[gridIndex(a, bj, c)] != 0) continue;
							var f = new Face();
							f.n = new DVec3((double)d0, (double)d1, (double)d2);
							DVec3 cc = centre(i, j, k);
							f.c = VesselL.add(cc, new DVec3(d0 * kCellWidthM / 2, d1 * kCellHeightM / 2, d2 * kCellWidthM / 2));
							f.area = (float)(d1 != 0 ? kCellWidthM * kCellWidthM : kCellWidthM * kCellHeightM);
							f.col = k * nx_ + i;
							faces_.Add(f);
						}
					}

			// Mass, centre of mass and inertia.
			double m = 0;
			DVec3 cm = new DVec3();
			for (int k = 0; k < nz_; ++k)
				for (int j = 0; j < ny_; ++j)
					for (int i = 0; i < nx_; ++i) {
						double mm = massOf[gridIndex(i, j, k)];
						if (mm <= 0) continue;
						m += mm;
						cm = VesselL.add(cm, VesselL.mul(centre(i, j, k), mm));
					}
			if (m <= 0) {
				m = 1;
				cm = centre(nx_ / 2, ny_ / 2, nz_ / 2);
			} else {
				cm = VesselL.mul(cm, 1.0 / m);
			}
			stats_.massKg = m;
			com_ = cm;
			invMass_ = 1.0 / m;
			Array.Clear(inertia_, 0, 9);
			for (int k = 0; k < nz_; ++k)
				for (int j = 0; j < ny_; ++j)
					for (int i = 0; i < nx_; ++i) {
						double mm = massOf[gridIndex(i, j, k)];
						if (mm <= 0) continue;
						DVec3 r = VesselL.sub(centre(i, j, k), cm);
						double rr = VesselL.dot(r, r);
						double[] v = { r.x, r.y, r.z };
						for (int a = 0; a < 3; ++a)
							for (int bb = 0; bb < 3; ++bb) inertia_[a * 3 + bb] += mm * ((a == bb ? rr : 0.0) - v[a] * v[bb]);
					}
			for (int a = 0; a < 3; ++a) inertia_[a * 3 + a] += m * 0.05;  // no thinner than a few centimetres in any direction
			if (!VesselL.invert3(inertia_, invInertia_))
				for (int a = 0; a < 3; ++a)
					for (int bb = 0; bb < 3; ++bb) invInertia_[a * 3 + bb] = a == bb ? 1.0 / inertia_[a * 3 + a] : 0.0;

			DVec3 left = VesselL.cross(new DVec3(0, 1, 0), forward_);
			for (int i = 0; i < oars_.Count; ++i) {
				Oar o = oars_[i];
				o.side = VesselL.dot(VesselL.sub(o.pivot, com_), left) >= 0 ? 1.0 : -1.0;
				oars_[i] = o;
			}
			var ext = new DVec3((b.max.x - b.min.x) * kTickM, (b.max.y - b.min.y) * kTickM, (b.max.z - b.min.z) * kTickM);
			radius_ = VesselL.len(ext) / 2;
			int bottoms = 0;
			foreach (Column col in cols_) bottoms += col.hasBottom ? 1 : 0;
			// Resting on the ground: sinks a few centimetres in with a third of its underside down.
			groundStiffness_ = m * kGravity / (0.04 * G.max(1.0, 0.3 * bottoms));
			groundDamping_ = 1.4 * G.sqrt(groundStiffness_ * m / G.max(1, bottoms));
			gridSurface_ = new double[nx_ * nz_];
			for (int i = 0; i < gridSurface_.Length; ++i) gridSurface_[i] = -1e9;
			colGround_ = new double[cols_.Count];
			for (int i = 0; i < colGround_.Length; ++i) colGround_[i] = -1e9;
			colNormal_ = new DVec3[cols_.Count];
			for (int i = 0; i < colNormal_.Length; ++i) colNormal_[i] = new DVec3(0, 1, 0);
			floodClock_ = 1e9;
		}

		// Moves it on by dt seconds at world time t.
		public void step(float dtIn, double t, VesselEnv env, IReadOnlyList<VesselLoad> loads = null) {
			loads ??= System.Array.Empty<VesselLoad>();
			if (cols_.Count == 0) return;
			double dt = G.min((double)dtIn, 0.1);
			if (dt <= 0) return;
			DVec3 mid = middle();
			float swell = 0;
			DVec3 current = new DVec3();
			env.water(mid.x, mid.z, ref swell, ref current);
			DVec3 wind = env.wind(t);
			// The water's surface over each column of the grid, and the ground under each column of the hull, for this frame.
			for (int k = 0; k < nz_; ++k)
				for (int i = 0; i < nx_; ++i) {
					DVec3 w = toWorld(new DVec3(((double)(gridMin_.x + i) + 0.5) * kCellWidthM, com_.y, ((double)(gridMin_.z + k) + 0.5) * kCellWidthM));
					gridSurface_[k * nx_ + i] = env.surface(w.x, w.z, t, swell);
				}
			for (int c = 0; c < cols_.Count; ++c) {
				if (!cols_[c].hasBottom) continue;
				DVec3 p = toWorld(new DVec3(cols_[c].x, cols_[c].bottom, cols_[c].z));
				double g = env.ground(p.x, p.z, p.y);
				colGround_[c] = g;
				colNormal_[c] = new DVec3(0, 1, 0);
				// Well into the ground: up against a bank rather than resting on the bottom, so push away from it.
				if (g - p.y > 0.15) {
					double d = kCellWidthM;
					double gx = env.ground(p.x + d, p.z, g + 0.3) - env.ground(p.x - d, p.z, g + 0.3);
					double gz = env.ground(p.x, p.z + d, g + 0.3) - env.ground(p.x, p.z - d, g + 0.3);
					colNormal_[c] = VesselL.normalized(new DVec3(-gx / (2 * d), 1, -gz / (2 * d)));
				}
			}
			flood(dt);
			int steps = G.max(1, (int)G.ceil(dt / VesselL.kStep));
			double h = dt / steps;
			for (int s = 0; s < steps; ++s) substep(h, loads, current, wind);
			collide(env);
		}

		struct HullCell {
			public double y = 0;           // local metres, the cell's middle
			public float solidVol = 0;     // cubic metres of parts in it
			public float airVol = 0;       // cubic metres of enclosed space in it that water may fill
			public int air = -1;           // index into fill_, or -1
			public HullCell() {}
		}
		struct Column {
			public double x = 0, z = 0;    // local metres, the column's middle
			public int gi = 0, gk = 0;     // grid column
			public int first = 0, count = 0;  // cells_[first .. first + count), lowest first
			public double bottom = 0;      // local metres: the underside of its lowest solid cell (for resting on the ground)
			public bool hasBottom = false;
			public Column() {}
		}
		struct Face {
			public DVec3 c;                // local metres, the face's middle
			public DVec3 n;                // local unit normal, out of the hull
			public float area = 0;         // square metres
			public int col = 0;            // the grid column it's in (into gridSurface_)
			public Face() {}
		}
		struct Oar {
			public DVec3 pivot, blade;     // local metres
			public double side = 0;        // +1 to port (left of the bow), -1 to starboard
			public Oar() {}
		}
		struct Sail {
			public DVec3 centre;           // local metres
			public double area = 0;
			public Sail() {}
		}

		int gridIndex(int i, int j, int k) => (j * nz_ + k) * nx_ + i;

		void flood(double dt) {
			floodClock_ += dt;
			if (floodClock_ >= VesselL.kFloodEvery && fill_.Count != 0) {
				floodClock_ = 0;
				// Water gets in from outside through empty cells under the surface.
				int n = kind_.Length;
				var wet = new byte[n];
				var q = new Queue<int>();
				// How much of each cell is under the surface (0 when its bottom is above it).
				double under(int i, int j, int k) {
					DVec3 w = toWorld(new DVec3(((double)(gridMin_.x + i) + 0.5) * kCellWidthM, ((double)(gridMin_.y + j) + 0.5) * kCellHeightM,
					                            ((double)(gridMin_.z + k) + 0.5) * kCellWidthM));
					return G.clamp((gridSurface_[k * nx_ + i] - w.y) / kCellHeightM + 0.5, 0.0, 1.0);
				}
				var level = new float[n];
				for (int j = 0; j < ny_; ++j)
					for (int k = 0; k < nz_; ++k)
						for (int i = 0; i < nx_; ++i) {
							int g = gridIndex(i, j, k);
							if (kind_[g] != 0) continue;
							double u = under(i, j, k);
							if (u <= 0) continue;
							wet[g] = 1;
							level[g] = (float)u;
							q.Enqueue(g);
						}
				while (q.Count != 0) {
					int g = q.Dequeue();
					int i = g % nx_, k = (g / nx_) % nz_, j = g / (nx_ * nz_);
					int[,] nb = { { i + 1, j, k }, { i - 1, j, k }, { i, j + 1, k }, { i, j - 1, k }, { i, j, k + 1 }, { i, j, k - 1 } };
					for (int ci = 0; ci < 6; ++ci) {
						int c0 = nb[ci, 0], c1 = nb[ci, 1], c2 = nb[ci, 2];
						if (c0 < 0 || c1 < 0 || c2 < 0 || c0 >= nx_ || c1 >= ny_ || c2 >= nz_) continue;
						int hh = gridIndex(c0, c1, c2);
						if (wet[hh] != 0 || kind_[hh] == 1) continue;
						double u = under(c0, c1, c2);
						if (u <= 0) continue;
						wet[hh] = 1;
						level[hh] = (float)u;
						q.Enqueue(hh);
					}
				}
				for (int g = 0; g < n; ++g)
					if (airOf_[g] >= 0) fillTarget_[airOf_[g]] = wet[g] != 0 ? level[g] : 0.0f;
			}
			for (int a = 0; a < fill_.Count; ++a) {
				float target = fillTarget_[a];
				if (fill_[a] < target) fill_[a] = G.min(target, fill_[a] + (float)(VesselL.kFillRate * dt));
				else fill_[a] = G.max(target, fill_[a] - (float)(VesselL.kDrainRate * dt));
			}
		}

		void substep(double h, IReadOnlyList<VesselLoad> loads, DVec3 current, DVec3 wind) {
			var R = new double[9];
			VesselL.quatMatrix(rot, R);
			var up = new DVec3(R[1], R[4], R[7]);
			DVec3 comW = toWorld(com_);
			double M = stats_.massKg;
			DVec3 F = new DVec3(0, -M * kGravity, 0), T = new DVec3();
			void push(DVec3 at, DVec3 f) {
				F = VesselL.add(F, f);
				T = VesselL.add(T, VesselL.cross(VesselL.sub(at, comW), f));
			}
			DVec3 pointVel(DVec3 p) => VesselL.add(vel, VesselL.cross(spin, VesselL.sub(p, comW)));
			double surfaceAtLocal(DVec3 local) {
				int i = G.clamp((int)(G.floor(local.x / kCellWidthM) - gridMin_.x), 0, nx_ - 1);
				int k = G.clamp((int)(G.floor(local.z / kCellWidthM) - gridMin_.z), 0, nz_ - 1);
				return gridSurface_[k * nx_ + i];
			}

			// Buoyancy, a column at a time: every cell under the surface pushes up by the water it keeps out.
			double under = 0, total = 0;
			foreach (Column col in cols_) {
				DVec3 @base = toWorld(new DVec3(col.x, 0, col.z));
				double s = gridSurface_[col.gk * nx_ + col.gi];
				double s0 = 0, s1 = 0;
				for (int c = col.first; c < col.first + col.count; ++c) {
					HullCell hc = cells_[c];
					total += hc.solidVol + hc.airVol;
					double wy = @base.y + up.y * hc.y;
					double frac = G.clamp((s - wy) / kCellHeightM + 0.5, 0.0, 1.0);
					if (frac <= 0) {
						if (up.y > 0) {
							for (int r = c + 1; r < col.first + col.count; ++r) total += cells_[r].solidVol + cells_[r].airVol;
							break;
						}
						continue;
					}
					// The part of the cell under the surface keeps water out, but for whatever water has got into it (from the
					// bottom up).
					double dry = hc.air >= 0 ? G.max(0.0, frac - (double)fill_[hc.air]) : 0.0;
					double vol = hc.solidVol * frac + hc.airVol * dry;
					double f = kWaterDensity * kGravity * vol;
					under += vol;
					s0 += f;
					s1 += hc.y * f;
				}
				if (s0 > 0) {
					F.y += s0;
					T = VesselL.add(T, VesselL.add(VesselL.cross(VesselL.sub(@base, comW), new DVec3(0, s0, 0)), VesselL.cross(up, new DVec3(0, s1, 0))));
				}
			}
			submerged_ = total > 0 ? under / total : 0;

			// Weight aboard.
			foreach (VesselLoad l in loads) push(l.pos, new DVec3(0, -l.kg * kGravity, 0));

			// The water's drag on the faces outside: pressure on those pushing into it, friction along the rest.
			foreach (Face f in faces_) {
				DVec3 p = toWorld(f.c);
				double depth = gridSurface_[f.col] - p.y;
				if (depth <= -kCellHeightM) continue;
				double wet = G.clamp(depth / kCellHeightM + 0.5, 0.0, 1.0);
				if (wet <= 0) continue;
				double area = f.area * wet;
				DVec3 n = VesselL.mulM(R, f.n);
				DVec3 v = VesselL.sub(pointVel(p), current);
				double vn = VesselL.dot(v, n);
				double press = VesselL.kLinearDrag * area * vn;
				if (vn > 0) press += 0.5 * kWaterDensity * VesselL.kFaceDrag * area * vn * vn;
				DVec3 vt = VesselL.sub(v, VesselL.mul(n, vn));
				DVec3 force = VesselL.sub(VesselL.mul(n, -press), VesselL.mul(vt, 0.5 * kWaterDensity * VesselL.kSkinDrag * area * VesselL.len(vt)));
				push(p, force);
			}

			// The rudder: a blade in the water behind, turned by the tiller. Only what's under the surface works.
			if (hasRudder_) {
				DVec3 top = toWorld(rudderTop_), bottom = toWorld(rudderBottom_);
				double s = surfaceAtLocal(rudderTop_);
				double wet = top.y > bottom.y ? G.clamp((s - bottom.y) / (top.y - bottom.y), 0.0, 1.0) : 0.0;
				if (wet > 0.02) {
					DVec3 p = VesselL.add(bottom, VesselL.mul(VesselL.sub(top, bottom), wet / 2));  // the middle of the wet part
					double delta = -(double)helm.rudder * kRudderTurn;
					DVec3 nl = VesselL.add(VesselL.mul(rudderSide_, G.cos(delta)), VesselL.mul(forward_, G.sin(delta)));
					DVec3 n = VesselL.mulM(R, nl);
					DVec3 v = VesselL.sub(pointVel(p), current);
					double sp = VesselL.len(v);
					if (sp > 1e-4) {
						double sa = VesselL.dot(v, n) / sp;
						double cn = (sa < 0 ? -1.0 : 1.0) * G.min(2 * VesselL.kPi * G.fabs(sa), 1.0 + 0.4 * G.fabs(sa));
						push(p, VesselL.mul(n, -0.5 * kWaterDensity * rudderArea_ * wet * sp * sp * cn));
					}
				}
			}

			DVec3 fwd = VesselL.normalized(new DVec3(VesselL.mulM(R, forward_).x, 0, VesselL.mulM(R, forward_).z));

			// Oars: one person rows, the effort shared among the oars that reach the water. Turning, the oars on one side pull
			// and the other side's back water.
			if (oars_.Count != 0 && (helm.row != 0 || helm.rudder != 0)) {
				var reach = new List<int>();
				for (int i = 0; i < oars_.Count; ++i) {
					DVec3 p = toWorld(oars_[i].pivot);
					if (p.y - surfaceAtLocal(oars_[i].blade) <= kOarReach || aground_) reach.Add(i);
				}
				if (reach.Count != 0) {
					double v = VesselL.dot(vel, fwd);
					double fade = G.clamp(1.0 - G.fabs(v) / 7.0, 0.0, 1.0);  // you can't pull faster than the stroke
					// Each oar pulls at its oarlock as if the boat sat level, so a heel doesn't make one side's oars pull harder.
					Quat level = quatAxisAngle(new DVec3(0, 1, 0), G.atan2(fwd.x, fwd.z) - G.atan2(forward_.x, forward_.z));
					foreach (int i in reach) {
						Oar o = oars_[i];
						double share = G.clamp((double)helm.row + o.side * (double)helm.rudder * (helm.row != 0 ? 0.6 : 1.0), -1.0, 1.0);
						double slow = (share > 0) == (v > 0) ? fade : 1.0;
						push(VesselL.add(comW, quatRotate(level, VesselL.sub(o.pivot, com_))), VesselL.mul(fwd, kRowForce * share * slow / (double)reach.Count));
					}
				}
			}

			// Sails, when set: a square sail turns itself to make the most of the wind it feels.
			if (helm.sails && sails_.Count != 0 && VesselL.len(fwd) > 0.5) {
				foreach (Sail s in sails_) {
					DVec3 p = toWorld(s.centre);
					DVec3 va = VesselL.sub(wind, pointVel(p));
					va.y = 0;
					double speedA = VesselL.len(va);
					if (speedA < 0.05) continue;
					DVec3 d = VesselL.mul(va, 1.0 / speedA);
					double cb = G.clamp(VesselL.dot(fwd, d), -1.0, 1.0);
					double drive = 0, side = 0;
					VesselL.sailCoefficients(G.acos(cb) * 180.0 / VesselL.kPi, ref drive, ref side);
					DVec3 lee = VesselL.normalized(VesselL.sub(d, VesselL.mul(fwd, cb)));
					double q = 0.5 * kAirDensity * s.area * speedA * speedA;
					// The extra pull goes into the drive alone: the push sideways, which heels the boat, is as real wind gives.
					// The drive pulls along the line through the middle of its weight, seen from above, at the sail's height: a
					// mast a stud off the middle (as one has to be on a hull an even number of studs wide), or a boat heeled by
					// what's aboard, doesn't slew round off the wind. The push sideways works where the sail is, so a sail well
					// forward lets the bow fall away downwind.
					DVec3 along = VesselL.mul(fwd, VesselL.dot(VesselL.sub(p, comW), fwd));
					push(new DVec3(comW.x + along.x, p.y, comW.z + along.z), VesselL.mul(fwd, q * drive * (drive > 0 ? VesselL.kSailPower : 1.0)));
					push(p, VesselL.mul(lee, q * side));
				}
			}

			// The anchor's line: slack within a few metres, then it pulls the boat back towards where the anchor lies.
			if (anchored && hasAnchor_) {
				DVec3 hp = toWorld(anchorHawse_);
				DVec3 d = VesselL.sub(anchorAt, hp);
				double depth = G.max(0.0, hp.y - anchorAt.y);
				d.y = 0;
				double dist = VesselL.len(d);
				double scope = G.sqrt(G.max(0.0, anchorRope_ * anchorRope_ - depth * depth));
				double slack = G.min(scope, 3.0);
				if (dist > slack) {
					double k = 1500 + 3 * M;
					DVec3 vh = pointVel(hp);
					vh.y = 0;
					DVec3 dir = VesselL.mul(d, 1.0 / dist);
					double pull = k * (dist - slack) + 2 * G.sqrt(k * M) * 0.5 * G.max(0.0, -VesselL.dot(vh, dir));
					push(hp, VesselL.mul(dir, pull));
				}
			}

			// Resting on the ground (or on something built): springy contact with friction, under each column.
			bool touching = false;
			for (int c = 0; c < cols_.Count; ++c) {
				Column col = cols_[c];
				if (!col.hasBottom) continue;
				DVec3 p = toWorld(new DVec3(col.x, col.bottom, col.z));
				double pen = colGround_[c] - p.y;
				if (pen <= 0) continue;
				touching = true;
				DVec3 n = colNormal_[c];
				DVec3 v = pointVel(p);
				double vn = VesselL.dot(v, n);
				double fn = groundStiffness_ * G.min(pen, 0.5) - groundDamping_ * vn;
				if (fn <= 0) continue;
				DVec3 vt = VesselL.sub(v, VesselL.mul(n, vn));
				double vtl = VesselL.len(vt);
				DVec3 force = VesselL.mul(n, fn);
				if (vtl > 1e-6) {
					double share = M / G.max(1, cols_.Count);
					double fr = G.min(VesselL.kFriction * fn, share * vtl / h * 0.5);
					force = VesselL.sub(force, VesselL.mul(vt, fr / vtl));
				}
				push(p, force);
			}
			aground_ = touching;

			// Move: semi-implicit Euler.
			vel = VesselL.add(vel, VesselL.mul(F, invMass_ * h));
			// World inverse inertia: R I^-1 R^T.
			DVec3 tl = quatUnrotate(rot, T);
			DVec3 al = VesselL.mulM(invInertia_, tl);
			spin = VesselL.add(spin, VesselL.mul(quatRotate(rot, al), h));
			// A little damping from the air, so nothing spins for ever.
			vel = VesselL.mul(vel, 1.0 - 0.02 * h);
			spin = VesselL.mul(spin, 1.0 - 0.3 * h);
			DVec3 newCom = VesselL.add(comW, VesselL.mul(vel, h));
			var w = new Quat(0, spin.x, spin.y, spin.z);
			Quat dq = quatMul(w, rot);
			rot = quatNormalize(new Quat(rot.w + 0.5 * h * dq.w, rot.x + 0.5 * h * dq.x, rot.y + 0.5 * h * dq.y, rot.z + 0.5 * h * dq.z));
			pos = VesselL.sub(newCom, quatRotate(rot, com_));
		}

		// Running into something built (a dock, a pier's posts): the hull stops moving into it.
		void collide(VesselEnv env) {
			DVec3 sum = new DVec3();
			int hits = 0;
			foreach (Face f in faces_) {
				if (G.fabs(f.n.y) > 0.5) continue;
				DVec3 p = toWorld(VesselL.add(f.c, VesselL.mul(f.n, 0.04)));
				if (!env.blocked(p)) continue;
				sum = VesselL.add(sum, dirToWorld(f.n));
				++hits;
			}
			if (hits == 0) return;
			sum.y = 0;
			DVec3 n = VesselL.normalized(sum);
			if (VesselL.len(n) < 0.5) return;
			double vn = VesselL.dot(vel, n);
			if (vn > 0) vel = VesselL.sub(vel, VesselL.mul(n, vn * 1.1));
			spin = VesselL.mul(spin, 0.6);
			pos = VesselL.sub(pos, VesselL.mul(n, 0.01));
		}

		readonly Scene scene_;
		List<VesselExtra> extras_ = new();
		VesselStats stats_ = new VesselStats();
		TickBox bounds_ = new TickBox();
		DVec3 com_;               // local metres
		double invMass_ = 0;
		readonly double[] inertia_ = new double[9];   // local, about the centre of mass
		readonly double[] invInertia_ = new double[9];
		double radius_ = 0;
		DVec3 forward_ = new DVec3(0, 0, 1);
		// The rudder's blade: its top and bottom edge's middles (local metres), its plane's normal when straight (local),
		// and its area.
		bool hasRudder_ = false;
		DVec3 rudderTop_, rudderBottom_, rudderSide_;
		double rudderArea_ = 0;
		readonly List<Oar> oars_ = new();
		readonly List<Sail> sails_ = new();
		bool hasAnchor_ = false;
		DVec3 anchorHawse_;
		double anchorRope_ = 0;

		// The hull, by column (rebuild()).
		readonly List<Column> cols_ = new();
		readonly List<HullCell> cells_ = new();
		readonly List<Face> faces_ = new();
		readonly List<float> fill_ = new(), fillTarget_ = new();
		readonly List<TickBox> lids_ = new();
		uint revision_ = 0;
		double totalAir_ = 0;
		// A grid over its bounds, a cell wider each way, for flooding: 0 open water or air, 1 solid, 2 enclosed.
		int nx_ = 0, ny_ = 0, nz_ = 0;
		IVec3 gridMin_;           // the grid's (0,0,0) cell in the lattice's cells
		byte[] kind_ = new byte[0];
		int[] airOf_ = new int[0];  // grid cell -> index into fill_, or -1
		double floodClock_ = 1e9;

		// Per frame: the water's surface over each grid column, and the ground under each hull column.
		double[] gridSurface_ = new double[0];
		double[] colGround_ = new double[0];
		DVec3[] colNormal_ = new DVec3[0];  // the ground's slope there: straight up where it's flat, sideways against a bank
		bool aground_ = false;
		double submerged_ = 0;
		double groundStiffness_ = 0, groundDamping_ = 0;
	}
}

file static class VesselL {
	public const double kPi = 3.14159265358979323846;

	public static DVec3 add(DVec3 a, DVec3 b) => new DVec3(a.x + b.x, a.y + b.y, a.z + b.z);
	public static DVec3 sub(DVec3 a, DVec3 b) => new DVec3(a.x - b.x, a.y - b.y, a.z - b.z);
	public static DVec3 mul(DVec3 a, double k) => new DVec3(a.x * k, a.y * k, a.z * k);
	public static double dot(DVec3 a, DVec3 b) => a.x * b.x + a.y * b.y + a.z * b.z;
	public static DVec3 cross(DVec3 a, DVec3 b) => new DVec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
	public static double len(DVec3 a) => G.sqrt(dot(a, a));
	public static DVec3 normalized(DVec3 a) {
		double l = len(a);
		return l > 1e-12 ? mul(a, 1.0 / l) : new DVec3();
	}

	public static void quatMatrix(survival.Quat q, double[] m) {
		double xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
		double xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
		m[0] = 1 - 2 * (yy + zz); m[1] = 2 * (xy - wz);     m[2] = 2 * (xz + wy);
		m[3] = 2 * (xy + wz);     m[4] = 1 - 2 * (xx + zz); m[5] = 2 * (yz - wx);
		m[6] = 2 * (xz - wy);     m[7] = 2 * (yz + wx);     m[8] = 1 - 2 * (xx + yy);
	}

	public static DVec3 mulM(double[] m, DVec3 v) =>
		new DVec3(m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z);

	public static bool invert3(double[] a, double[] @out) {
		double det = a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) + a[2] * (a[3] * a[7] - a[4] * a[6]);
		if (G.fabs(det) < 1e-12) return false;
		double k = 1.0 / det;
		@out[0] = (a[4] * a[8] - a[5] * a[7]) * k;
		@out[1] = (a[2] * a[7] - a[1] * a[8]) * k;
		@out[2] = (a[1] * a[5] - a[2] * a[4]) * k;
		@out[3] = (a[5] * a[6] - a[3] * a[8]) * k;
		@out[4] = (a[0] * a[8] - a[2] * a[6]) * k;
		@out[5] = (a[2] * a[3] - a[0] * a[5]) * k;
		@out[6] = (a[3] * a[7] - a[4] * a[6]) * k;
		@out[7] = (a[1] * a[6] - a[0] * a[7]) * k;
		@out[8] = (a[0] * a[4] - a[1] * a[3]) * k;
		return true;
	}

	// A part-local point (ticks, possibly fractional) turned by a lattice orientation.
	public static DVec3 turn(Orientation o, DVec3 v) {
		IVec3 ax = o.apply(new IVec3(1, 0, 0)), ay = o.apply(new IVec3(0, 1, 0)), az = o.apply(new IVec3(0, 0, 1));
		return new DVec3(ax.x * v.x + ay.x * v.y + az.x * v.z, ax.y * v.x + ay.y * v.y + az.y * v.z, ax.z * v.x + ay.z * v.y + az.z * v.z);
	}

	public static DVec3 partPointM(PartInstance p, DVec3 ticks) {
		DVec3 t = turn(p.rot, ticks);
		return new DVec3((p.pos.x + t.x) * kTickM, (p.pos.y + t.y) * kTickM, (p.pos.z + t.z) * kTickM);
	}

	public static DVec3 ivec(IVec3 v) => new DVec3((double)v.x, (double)v.y, (double)v.z);

	// A square sail's push from the wind, by the angle between where the boat heads and where the wind blows to (0 with
	// the wind dead astern, 180 dead ahead): along the heading, and sideways (to leeward). It turns itself to make the
	// most of it; it can't sail closer than about 60 degrees to the wind.
	static readonly double[,] kTable = { { 0, 1.1, 0.0 }, { 60, 1.05, 0.35 }, { 90, 0.9, 0.5 },
	                                     { 110, 0.45, 0.6 }, { 125, -0.05, 0.25 }, { 180, -0.15, 0.0 } };
	public static void sailCoefficients(double beta, ref double drive, ref double side) {
		for (int i = 0; i < 5; ++i)
			if (beta <= kTable[i + 1, 0]) {
				double u = (beta - kTable[i, 0]) / (kTable[i + 1, 0] - kTable[i, 0]);
				drive = kTable[i, 1] + (kTable[i + 1, 1] - kTable[i, 1]) * u;
				side = kTable[i, 2] + (kTable[i + 1, 2] - kTable[i, 2]) * u;
				return;
			}
		drive = -0.15;
		side = 0;
	}

	public static readonly int[,] kDirs = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };

	public const double kCellVolume = survival.Vessel.kCellWidthM * survival.Vessel.kCellHeightM * survival.Vessel.kCellWidthM;
	public const long kCellTicks = kTicksPerStud * kTicksPerPlate * kTicksPerStud;
	public const double kStep = 1.0 / 240;           // seconds: the longest physics step
	public const double kFloodEvery = 0.1;           // seconds between working out where water can get in
	public const double kFillRate = 0.35, kDrainRate = 0.2;  // share of a cell a second
	// The water's drag is gentler than a real hull of square bricks would feel, and the sails pull harder than real
	// cloth: brick boats should get going, and crossing a seaway shouldn't take all evening.
	public const double kFaceDrag = 0.35, kSkinDrag = 0.006, kLinearDrag = 100;
	public const double kSailPower = 4.5;
	public const double kFriction = 0.3;
}
