// src/survival/SurvivalVessels.cpp: vessels in the survival world: launching a hull you built at the water's edge, the
// helm, the anchor, building and workstations aboard, and moving them on each tick. Vessel.cs does the floating; this is
// the world around it.
using Life = PolyBrick.life;

namespace PolyBrick;

public static partial class survival {
	public sealed partial class SurvivalWorld {
		// ---- The world as a vessel sees it ----------------------------------------------------------------------------

		sealed class VesselWorld : VesselEnv {
			public VesselWorld(SurvivalWorld w) { w_ = w; }

			public override void water(double x, double z, ref float swell, ref DVec3 current) {
				world.WaterPoint p = world.waterPoint(w_.terrain_, x, z);
				swell = p.water ? p.scale : 0.0f;
				current = new DVec3(p.flowX, 0, p.flowZ);
			}

			public override double surface(double x, double z, double t, float swell) =>
				swell > 0 ? w_.waves_.height(x, z, t, swell) : 0.0;

			public override double ground(double x, double z, double nearY) {
				long cx = (long)G.floor(x / SVL.kCellM), cz = (long)G.floor(z / SVL.kCellM);
				double limit = nearY + 0.5;
				double g = (double)w_.terrain_.surfaceY(cx, cz) * kPlateM;
				if (g > limit) {
					// An overhang (or a bridge of earth) over it: the highest solid cell under the limit.
					long y = (long)G.floor(limit / kPlateM);
					long stop = y - 200;
					while (y > stop && !w_.terrain_.solid(cx, y - 1, cz)) --y;
					g = y > stop ? (double)y * kPlateM : -1e3;
				}
				// Something built: a pier's deck, a slipway.
				long tx = (long)G.floor(x / kTickM), tz = (long)G.floor(z / kTickM);
				long yTop = (long)G.floor(limit / kTickM);
				long yBot = G.max((long)G.floor(g / kTickM), yTop - 400);
				if (yBot < yTop) {
					long top = 0;
					if (w_.scene_.solidIn(new TickBox(new IVec3(tx, yBot, tz), new IVec3(tx + 1, yTop, tz + 1)), ref top)) g = G.max(g, (double)top * kTickM);
				}
				return g;
			}

			public override bool blocked(DVec3 p) {
				var t = new IVec3((long)G.floor(p.x / kTickM), (long)G.floor(p.y / kTickM), (long)G.floor(p.z / kTickM));
				var box = new TickBox(t, new IVec3(t.x + 1, t.y + 1, t.z + 1));
				return w_.scene_.solidIn(box) || w_.boxHitsStation(box);
			}

			public override DVec3 wind(double t) => w_.windAt(t);

			readonly SurvivalWorld w_;
		}

		// The wind now (metres per second, level): the world's prevailing wind, swinging slowly, stronger when the sea is
		// rough, with gusts.
		public DVec3 windAt(double t) {
			// The prevailing wind swings up to about 35 degrees either way over an hour or so, blows harder when the sea is
			// rough, and gusts.
			ulong seed = gen_.settings().seed;
			double swing = 0.61 * SVL.smooth1(seed, SVL.kWindSalt, t / 2400.0);
			double gust = 1.0 + 0.2 * SVL.smooth1(seed, SVL.kWindSalt + 1, t / 9.0) + 0.1 * SVL.smooth1(seed, SVL.kWindSalt + 2, t / 2.7);
			double speed = (3.0 + 5.0 * waves_.seaState(t)) * gust;
			double c = G.cos(swing), s = G.sin(swing);
			double wx = waves_.windX(), wz = waves_.windZ();
			return new DVec3((wx * c - wz * s) * speed, 0, (wx * s + wz * c) * speed);
		}

		// ---- Finding them ---------------------------------------------------------------------------------------------

		public Vessel vessel(uint id) {
			foreach (Vessel v in vessels_)
				if (v.id == id) return v;
			return null;
		}

		// Stations aboard a vessel count towards its weight: call after they change.
		void refreshVessel(Vessel v) {
			var extras = new List<VesselExtra>();
			foreach (Station s in stations_) {
				if (s.vessel != v.id) continue;
				TickBox t = stationTicks(s);
				IVec3 sz = t.size();
				double m3 = (double)sz.x * (double)sz.y * (double)sz.z * kTickM * kTickM * kTickM;
				extras.Add(new VesselExtra(t, m3 * (rules_.station(s.def).fuel ? SVL.kHeavyStationKgPerM3 : SVL.kStationKgPerM3)));
			}
			v.setExtras(extras);
			v.rebuild();
		}

		bool boxHitsStationOn(uint vid, TickBox t, uint except = 0) {
			foreach (Station s in stations_)
				if (s.vessel == vid && s.id != except && SVL.overlaps(stationTicks(s), t)) return true;
			return false;
		}

		// ---- Launching ------------------------------------------------------------------------------------------------

		// A hull built from bricks becomes a vessel when you use its rudder: everything joined to the rudder, and the
		// workstations standing on it, float off together. It must reach the water. Its parts then sit in a lattice of
		// their own, so you build on it (and pick bits off it) as anywhere else.
		public Result canLaunch(PartId rudder) {
			if (player_.dead) return Result.no("");
			PartInstance? found = scene_.find(rudder);
			if (found == null) return Result.no("Nothing there");
			PartInstance r = found.Value;
			if (rules_.parts().part(r.def).function.kind != "rudder") return Result.no("Launch a boat from its rudder");
			if (!r.rot.upright()) return Result.no("The rudder must hang upright");
			if (!inReach(SVL.metres(SVL.middleTicks(scene_.worldBounds(r))))) return Result.no("Too far away");
			List<PartId> ids = scene_.assemblyOf(rudder);
			if (ids.Count < 2) return Result.no("Fix the rudder to the stern of a hull first");
			if (ids.Count > kMaxVesselParts) return Result.no("Too many parts to float as one boat");
			TickBox b = scene_.worldBounds(r);
			foreach (PartId id in ids) b = SVL.growBox(b, scene_.worldBounds(scene_.find(id).Value));
			IVec3 sz = b.size();
			if ((double)G.max(G.max(sz.x, sz.y), sz.z) * kTickM > kMaxVesselM) return Result.no("Too big to float as one boat");
			// It has to reach the water: its keel no higher than a little over the sea, and open water under or beside it.
			if ((double)b.min.y * kTickM > 0.6) return Result.no("It's too high up: build it at the water's edge");
			long x0 = floorDiv(b.min.x, kTicksPerStud) - 1, x1 = floorDiv(b.max.x - 1, kTicksPerStud) + 1;
			long z0 = floorDiv(b.min.z, kTicksPerStud) - 1, z1 = floorDiv(b.max.z - 1, kTicksPerStud) + 1;
			long step = G.max(1L, G.max(x1 - x0, z1 - z0) / 48);
			bool water = false, ice = false;
			for (long x = x0; x <= x1 && !water; x += step)
				for (long z = z0; z <= z1 && !water; z += step) {
					if (terrain_.openWater(x, -1, z)) water = true;
					else if (terrain_.water(x, -1, z) && terrain_.frozenOver(x, z)) ice = true;
				}
			if (!water) return Result.no(ice ? "The water is frozen" : "It must touch the water to launch");
			return Result.yes("Launch");
		}

		public Result launch(PartId rudder) {
			uint id = 0;
			return launch(rudder, ref id);
		}

		public Result launch(PartId rudder, ref uint vesselId) {
			Result r = canLaunch(rudder);
			if (!r.ok) return r;
			PartInstance rp = scene_.find(rudder).Value;
			List<PartId> ids = scene_.assemblyOf(rudder);
			// Its lattice lines up with the world's to begin with, its origin at the rudder's cell: every part keeps its
			// place and the workstations on it their cells.
			var o = new IVec3(floorDiv(rp.pos.x, kTicksPerStud) * kTicksPerStud, floorDiv(rp.pos.y, kTicksPerPlate) * kTicksPerPlate,
			                  floorDiv(rp.pos.z, kTicksPerStud) * kTicksPerStud);
			var v = new Vessel(rules_.parts());
			v.id = nextVessel_++;
			v.pos = SVL.metres(new DVec3((double)o.x, (double)o.y, (double)o.z));
			// Workstations standing on the hull go with it.
			var hull = new List<TickBox>(ids.Count);
			foreach (PartId id in ids) hull.Add(scene_.worldBounds(scene_.find(id).Value));
			foreach (Station s in stations_) {
				if (s.vessel != 0) continue;
				TickBox t = stationTicks(s);
				var below = new TickBox(new IVec3(t.min.x, t.min.y - 1, t.min.z), new IVec3(t.max.x, t.min.y, t.max.z));
				foreach (TickBox h in hull)
					if (SVL.overlaps(h, below)) {
						s.vessel = v.id;
						s.cell = new world.CellPos(s.cell.x - o.x / kTicksPerStud, s.cell.y - o.y / kTicksPerPlate, s.cell.z - o.z / kTicksPerStud);
						break;
					}
			}
			// The parts move into its lattice, keeping their ids there.
			var moved = new List<PartInstance>(ids.Count);
			foreach (PartId id in ids) {
				var p = new PartInstance();
				if (scene_.removePart(id, ref p)) moved.Add(p);
			}
			scene_.takeEvents();
			var loose = new PlacementOptions();
			loose.requireConnection = false;
			foreach (PartInstance p0 in moved) {
				PartInstance p = p0;
				p.pos = new IVec3(p.pos.x - o.x, p.pos.y - o.y, p.pos.z - o.z);
				v.scene().addPart(p, loose);
			}
			v.scene().takeEvents();
			refreshVessel(v);
			vesselId = v.id;
			VesselStats st = v.stats();
			vessels_.Add(v);
			string what = "Launched";
			if (st.oars != 0 || st.sails != 0) {
				what += ":";
				if (st.oars != 0) what += " " + toStr(st.oars) + (st.oars == 1 ? " oar" : " oars");
				if (st.sails != 0) what += (st.oars != 0 ? "," : "") + " " + toStr(st.sails) + (st.sails == 1 ? " sail" : " sails");
			}
			return Result.yes(what);
		}

		// ---- Building aboard ------------------------------------------------------------------------------------------

		// p in the vessel's ticks.
		public Result canPlacePartOn(uint vid, PartInstance p) {
			if (player_.dead) return Result.no("");
			Vessel v = vessel(vid);
			if (v == null) return Result.no("Nothing there");
			if (p.def >= rules_.parts().parts().Count) return Result.no("Unknown part");
			if (player_.inv.partCount(p.def, p.material) < 1) return Result.no("You have none of those");
			if (v.scene().partCount() >= kMaxVesselParts) return Result.no("It can't take any more parts");
			var pl = new Placement();
			pl.def = p.def;
			pl.frame = p.frame;
			pl.pos = p.pos;
			pl.rot = p.rot;
			PlacementResult res = v.scene().evaluate(pl);
			if (!res.valid) return Result.no(res.reason.Length == 0 ? "It doesn't fit there" : res.reason);
			PartInstance q = p;
			TickBox b = v.scene().worldBounds(q);
			if (!inReach(v.ticksToWorld(SVL.middleTicks(b)))) return Result.no("Too far away");
			if (boxHitsStationOn(vid, b)) return Result.no("A workstation is in the way");
			// Not inside you: your box, as the vessel sees it (a little narrower, as it's turned).
			double hw = kPlayerWidth * 0.35;
			DVec3 lo = new DVec3(1e300, 1e300, 1e300), hi = new DVec3(-1e300, -1e300, -1e300);
			for (int c = 0; c < 8; ++c) {
				var w = new DVec3(player_.pos.x + ((c & 1) != 0 ? hw : -hw), player_.pos.y + ((c & 2) != 0 ? kPlayerHeight : 0.05),
				                  player_.pos.z + ((c & 4) != 0 ? hw : -hw));
				DVec3 t = v.worldToTicks(w);
				lo = new DVec3(G.min(lo.x, t.x), G.min(lo.y, t.y), G.min(lo.z, t.z));
				hi = new DVec3(G.max(hi.x, t.x), G.max(hi.y, t.y), G.max(hi.z, t.z));
			}
			if (lo.x < b.max.x && b.min.x < hi.x && lo.y < b.max.y && b.min.y < hi.y && lo.z < b.max.z && b.min.z < hi.z)
				return Result.no("You're standing there");
			return Result.yes();
		}

		public Result placePartOn(uint vid, PartInstance p) {
			Result r = canPlacePartOn(vid, p);
			if (!r.ok) return r;
			Vessel v = vessel(vid);
			p.id = v.scene().allocateId();
			string reason = "";
			if (!v.scene().addPart(p, new PlacementOptions(), ref reason)) return Result.no(reason);
			v.scene().takeEvents();
			player_.inv.removePart(p.def, p.material);
			refreshVessel(v);
			return Result.yes();
		}

		public Result dismantleFrom(uint vid, PartId id) {
			if (player_.dead) return Result.no("");
			Vessel v = vessel(vid);
			if (v == null) return Result.no("Nothing there");
			PartInstance? p = v.scene().find(id);
			if (p == null) return Result.no("Nothing there");
			TickBox b = v.scene().worldBounds(p.Value);
			if (!inReach(v.ticksToWorld(SVL.middleTicks(b)))) return Result.no("Too far away");
			// A workstation standing on it would be left in the air.
			var above = new TickBox(new IVec3(b.min.x, b.max.y, b.min.z), new IVec3(b.max.x, b.max.y + 1, b.max.z));
			if (boxHitsStationOn(vid, above)) return Result.no("A workstation stands on it");
			var removed = new PartInstance();
			if (!v.scene().removePart(id, ref removed)) return Result.no("Nothing there");
			v.scene().takeEvents();
			player_.inv.addPart(removed.def, removed.material);
			bool stationsAboard = false;
			foreach (Station s in stations_) stationsAboard = stationsAboard || s.vessel == vid;
			if (v.scene().partCount() == 0 && !stationsAboard) {
				if (helm_ == vid) helm_ = 0;
				vessels_.RemoveAt(vessels_.FindIndex(u => u.id == vid));
			} else {
				refreshVessel(v);
				if (helm_ == vid && SVL.rudderOf(v) == null) helm_ = 0;
			}
			return Result.yes("+ 1 " + rules_.parts().part(removed.def).name);
		}

		// A workstation on a vessel's deck (cell in its lattice's cells).
		public Result canPlaceStationOn(uint vid, int slot, world.CellPos cell, int rot) {
			if (player_.dead) return Result.no("");
			Vessel v = vessel(vid);
			if (v == null) return Result.no("Nothing there");
			if (slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ItemStack s = player_.inv.slots[slot];
			if (s.empty() || rules_.item(s.item).placesStation == kHand) return Result.no("That isn't a workstation");
			StationIndex def = rules_.item(s.item).placesStation;
			world.CellPos lo = default, hi = default;
			stationBox(def, cell, rot, ref lo, ref hi);
			var t = new TickBox(new IVec3(lo.x * kTicksPerStud, lo.y * kTicksPerPlate, lo.z * kTicksPerStud),
			                    new IVec3(hi.x * kTicksPerStud, hi.y * kTicksPerPlate, hi.z * kTicksPerStud));
			if (!inReach(v.ticksToWorld(SVL.middleTicks(t)))) return Result.no("Too far away");
			// A deck under most of it, and room for it.
			int under = 0, total = 0;
			for (long x = lo.x; x < hi.x; ++x)
				for (long z = lo.z; z < hi.z; ++z) {
					++total;
					var below = new TickBox(new IVec3(x * kTicksPerStud + 2, (lo.y - 1) * kTicksPerPlate, z * kTicksPerStud + 2),
					                        new IVec3(x * kTicksPerStud + 8, lo.y * kTicksPerPlate, z * kTicksPerStud + 8));
					if (v.scene().solidIn(below)) ++under;
				}
			if (under * 3 < total * 2) return Result.no("It needs a flat deck under it");
			if (v.scene().solidIn(t)) return Result.no("A part is in the way");
			if (boxHitsStationOn(vid, t)) return Result.no("Another workstation is in the way");
			return Result.yes(rules_.station(def).name);
		}

		public Result placeStationOn(uint vid, int slot, world.CellPos cell, int rot) {
			Result r = canPlaceStationOn(vid, slot, cell, rot);
			if (!r.ok) return r;
			ref ItemStack s = ref player_.inv.slots[slot];
			var st = new Station();
			st.id = nextStation_++;
			st.def = rules_.item(s.item).placesStation;
			st.vessel = vid;
			st.cell = cell;
			st.rot = rot & 3;
			st.items = arrayOf(rules_.station(st.def).slots, () => new ItemStack());
			st.updated = time_;
			stations_.Add(st);
			if (--s.count <= 0) s = new ItemStack();
			refreshVessel(vessel(vid));
			return Result.yes("Placed " + rules_.station(st.def).name);
		}

		// ---- The helm and the anchor ----------------------------------------------------------------------------------

		// Where the one at the helm stands (world metres, feet), just forward of the rudder.
		public bool helmSpot(uint vid, ref DVec3 feet) {
			Vessel v = vessel(vid);
			if (v == null) return false;
			PartInstance? found = SVL.rudderOf(v);
			if (found == null) return false;
			PartInstance r = found.Value;
			// Just forward of the tiller's end, on whatever is under it there.
			PartDef d = rules_.parts().part(r.def);
			DVec3 a = d.function.a;
			DVec3 spot = SVL.partPoint(r, new DVec3(a.x, a.y, (double)d.bounds.max.z + 8));
			DVec3 mount = SVL.partPoint(r, new DVec3(a.x, a.y, a.z));
			long sx = (long)G.floor(spot.x), sz = (long)G.floor(spot.z);
			long yTop = (long)G.floor(G.max(spot.y, mount.y)) + 12;
			long top = 0;
			double y = mount.y;
			if (v.scene().solidIn(new TickBox(new IVec3(sx - 3, v.bounds().min.y, sz - 3), new IVec3(sx + 3, yTop, sz + 3)), ref top)) y = (double)top;
			feet = v.ticksToWorld(new DVec3(spot.x, y, spot.z));
			return true;
		}

		// The helm: take it at a vessel's rudder, then say each frame what you ask of it; leaving centres the tiller and
		// stops the oars (set sails stay set).
		public Result takeHelm(uint vid) {
			if (player_.dead) return Result.no("");
			Vessel v = vessel(vid);
			if (v == null) return Result.no("Nothing there");
			PartInstance? r = SVL.rudderOf(v);
			if (r == null) return Result.no("It has no rudder to steer by");
			if (v.capsized()) return Result.no("It's capsized: right it first");
			var spot = new DVec3();
			helmSpot(vid, ref spot);
			if (!inReach(spot) && !inReach(v.ticksToWorld(SVL.middleTicks(v.scene().worldBounds(r.Value))))) return Result.no("Too far away");
			helm_ = vid;
			v.helm.rudder = 0;
			v.helm.row = 0;
			return Result.yes("You take the helm");
		}

		public void leaveHelm() {
			Vessel v = vessel(helm_);
			if (v != null) {
				v.helm.rudder = 0;
				v.helm.row = 0;
			}
			helm_ = 0;
		}

		public void steer(Helm h) {
			Vessel v = vessel(helm_);
			if (v == null || player_.dead) return;
			v.helm.rudder = G.clamp(h.rudder, -1.0f, 1.0f);
			v.helm.row = G.clamp(h.row, -1.0f, 1.0f);
			v.helm.sails = h.sails;
		}

		public Result toggleAnchor(uint vid) {
			if (player_.dead) return Result.no("");
			Vessel v = vessel(vid);
			var h = new DVec3();
			double rope = 0;
			if (v == null || !v.hawse(ref h, ref rope)) return Result.no("It has no anchor");
			if (helm_ != vid && !inReach(h)) return Result.no("Too far away");
			if (v.anchored) {
				v.anchored = false;
				return Result.yes("Anchor up");
			}
			double g = vesselWorld_.ground(h.x, h.z, h.y - 1.0);
			if (h.y - g > rope) return Result.no("Too deep here for the anchor's line (" + toStr((int)rope) + " m)");
			v.anchored = true;
			v.anchorAt = new DVec3(h.x, g, h.z);
			return Result.yes("Anchor down");
		}

		// Capsized: set it upright again.
		public Result rightVessel(uint vid) {
			if (player_.dead) return Result.no("");
			Vessel v = vessel(vid);
			if (v == null) return Result.no("Nothing there");
			if (!v.capsized()) return Result.no("It's upright");
			if (SVL.dist(v.middle(), player_.pos) > v.radius() + kReach) return Result.no("Too far away");
			v.right();
			return Result.yes("You heave it upright");
		}

		// ---- What's where ---------------------------------------------------------------------------------------------

		// The nearest vessel part along a ray (world metres); the hit is in the vessel's ticks.
		public bool raycastVessel(DVec3 o, DVec3 d, double maxM, ref uint vid, ref RayHit hit) {
			bool found = false;
			double best = maxM;
			foreach (Vessel v in vessels_) {
				// Only those the ray passes near.
				DVec3 rel = SVL.sub(v.middle(), o);
				double along = SVL.dot(rel, d);
				if (along < -v.radius() || along > best + v.radius()) continue;
				if (SVL.len(SVL.sub(rel, SVL.mul(d, along))) > v.radius() + 0.5) continue;
				DVec3 lo = v.worldToTicks(o), ld = v.dirToLocal(d);
				var h = new RayHit();
				if (!v.scene().raycast(lo, ld, ref h)) continue;
				double tM = h.t * kTickM;
				if (tM > best) continue;
				best = tM;
				found = true;
				vid = v.id;
				hit = h;
				hit.t = tM;
				hit.point = SVL.add(lo, SVL.mul(ld, h.t));
			}
			return found;
		}

		// Is a vessel's hull (or a workstation aboard) in this box (world metres; a body: tested as the same size stood
		// upright on the vessel's deck, turning and heeling with it)? `top`: the highest top among what was hit (world
		// metres), and `vessel` which one.
		public bool vesselSolid(DVec3 lo, DVec3 hi) {
			double top = 0;
			uint vid = 0;
			return vesselSolid(lo, hi, ref top, ref vid);
		}

		public bool vesselSolid(DVec3 lo, DVec3 hi, ref double top) {
			uint vid = 0;
			return vesselSolid(lo, hi, ref top, ref vid);
		}

		public bool vesselSolid(DVec3 lo, DVec3 hi, ref double top, ref uint vid) {
			bool any = false;
			DVec3 c = SVL.mul(SVL.add(lo, hi), 0.5);
			double reach = SVL.len(SVL.sub(hi, lo));
			foreach (Vessel v in vessels_) {
				if (SVL.dist(c, v.middle()) > v.radius() + reach) continue;
				// The same box stood upright in the vessel's own frame, from the middle of its bottom: a body is about as wide
				// whichever way it faces, and a box turned with the vessel doesn't swell as the vessel heels or turns (one
				// bounding the world box's corners would, reaching into what's beside you and lifting you onto it).
				DVec3 m = v.worldToTicks(new DVec3((lo.x + hi.x) * 0.5, lo.y, (lo.z + hi.z) * 0.5));
				double hx = (hi.x - lo.x) * 0.5 / kTickM, hz = (hi.z - lo.z) * 0.5 / kTickM, h = (hi.y - lo.y) / kTickM;
				DVec3 mn = new DVec3(m.x - hx, m.y, m.z - hz), mx = new DVec3(m.x + hx, m.y + h, m.z + hz);
				var b = new TickBox(new IVec3((long)G.floor(mn.x), (long)G.floor(mn.y), (long)G.floor(mn.z)),
				                    new IVec3((long)G.ceil(mx.x), (long)G.ceil(mx.y), (long)G.ceil(mx.z)));
				long t = 0;
				bool hit = v.scene().solidIn(b, ref t);
				foreach (Station s in stations_) {
					if (s.vessel != v.id) continue;
					TickBox sb = stationTicks(s);
					if (!SVL.overlaps(sb, b)) continue;
					t = hit ? G.max(t, sb.max.y) : sb.max.y;
					hit = true;
				}
				if (!hit) continue;
				double y = v.ticksToWorld(new DVec3((mn.x + mx.x) * 0.5, (double)t, (mn.z + mx.z) * 0.5)).y;
				top = any ? G.max(top, y) : y;
				vid = v.id;
				any = true;
			}
			return any;
		}

		// The vessel you'd be standing on or in at this point (world metres, your feet): one with something of it under
		// the point within `depthM`, the point being over its bottom. 0 if none.
		public uint vesselUnder(DVec3 feet, double depthM = 2.5) {
			foreach (Vessel v in vessels_) {
				if (SVL.dist(feet, v.middle()) > v.radius() + 0.5) continue;
				DVec3 t = v.worldToTicks(feet);
				TickBox b = v.bounds();
				if (t.y < (double)b.min.y || t.x < b.min.x - 3 || t.x > b.max.x + 3 || t.z < b.min.z - 3 || t.z > b.max.z + 3) continue;
				long x = (long)G.floor(t.x), z = (long)G.floor(t.z);
				long y = (long)G.floor(t.y);
				var col = new TickBox(new IVec3(x - 3, G.max(b.min.y, y - (long)(depthM / kTickM)), z - 3), new IVec3(x + 3, y + 2, z + 3));
				if (col.min.y < col.max.y && v.scene().solidIn(col)) return v.id;
				foreach (Station s in stations_)
					if (s.vessel == v.id && SVL.overlaps(stationTicks(s), col)) return v.id;
			}
			return 0;
		}

		// ---- Moving them on -------------------------------------------------------------------------------------------

		void updateVessels(float dt) {
			if (helm_ != 0 && (vessel(helm_) == null || player_.dead)) helm_ = 0;
			foreach (Vessel v in vessels_) {
				if (SVL.dist(v.middle(), player_.pos) > kVesselActiveM + v.radius()) continue;  // it waits for you
				var crew = new VesselLoad(player_.pos, kCrewKg);
				bool aboard = !player_.dead && (aboard_ == v.id || helm_ == v.id);
				v.step(dt, time_, vesselWorld_, aboard ? new[] { crew } : Array.Empty<VesselLoad>());
			}
		}
	}
}

file static class SVL {
	public const double kCellM = world.kCellM;
	public static DVec3 add(DVec3 a, DVec3 b) => new DVec3(a.x + b.x, a.y + b.y, a.z + b.z);
	public static DVec3 sub(DVec3 a, DVec3 b) => new DVec3(a.x - b.x, a.y - b.y, a.z - b.z);
	public static DVec3 mul(DVec3 a, double k) => new DVec3(a.x * k, a.y * k, a.z * k);
	public static double dot(DVec3 a, DVec3 b) => a.x * b.x + a.y * b.y + a.z * b.z;
	public static double len(DVec3 a) => G.sqrt(dot(a, a));
	public static double dist(DVec3 a, DVec3 b) => len(sub(a, b));
	public static bool overlaps(TickBox a, TickBox b) =>
		a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z &&
		b.min.z < a.max.z;

	public const double kStationKgPerM3 = 150;    // a workstation's weight for its size (a stove or a furnace weighs more)
	public const double kHeavyStationKgPerM3 = 450;
	public const ulong kWindSalt = 0x57A1D;

	// A part-local point (ticks, possibly fractional) in its lattice's ticks.
	public static DVec3 partPoint(PartInstance p, DVec3 v) {
		IVec3 ax = p.rot.apply(new IVec3(1, 0, 0)), ay = p.rot.apply(new IVec3(0, 1, 0)), az = p.rot.apply(new IVec3(0, 0, 1));
		return new DVec3(p.pos.x + ax.x * v.x + ay.x * v.y + az.x * v.z, p.pos.y + ax.y * v.x + ay.y * v.y + az.y * v.z,
		                 p.pos.z + ax.z * v.x + ay.z * v.y + az.z * v.z);
	}

	public static DVec3 middleTicks(TickBox b) => new DVec3((b.min.x + b.max.x) * 0.5, (b.min.y + b.max.y) * 0.5, (b.min.z + b.max.z) * 0.5);

	public static DVec3 metres(DVec3 ticks) => new DVec3(ticks.x * kTickM, ticks.y * kTickM, ticks.z * kTickM);

	// Smooth noise in one dimension, -1..1.
	public static double smooth1(ulong seed, ulong salt, double x) {
		double f = G.floor(x);
		long i = (long)f;
		double a = noise.unit(noise.hash(seed, salt, i, 0)) * 2 - 1, b = noise.unit(noise.hash(seed, salt, i + 1, 0)) * 2 - 1;
		return a + (b - a) * noise.fade(x - f);
	}

	public static TickBox growBox(TickBox a, TickBox b) =>
		new TickBox(new IVec3(G.min(a.min.x, b.min.x), G.min(a.min.y, b.min.y), G.min(a.min.z, b.min.z)),
		            new IVec3(G.max(a.max.x, b.max.x), G.max(a.max.y, b.max.y), G.max(a.max.z, b.max.z)));

	// The rudder a vessel steers by: the first upright one, as Vessel::rebuild picks it.
	public static PartInstance? rudderOf(survival.Vessel v) {
		PartLibrary lib = v.scene().library();
		foreach (PartInstance p in v.scene().parts())
			if (lib.part(p.def).function.kind == "rudder" && p.rot.upright()) return p;
		return null;
	}
}
