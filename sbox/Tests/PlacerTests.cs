// tests/placer_tests.cpp: snapping held parts to the ground and to the construction (src/editor/Placer), and the
// first-person body (src/game/Walker). The C++ suite's settings, controls and updater checks have no C# side: s&box has
// its own settings, input and updates. Run from the repository root.
using PolyBrick;

static class PlacerTests {
	static PartLibrary g_lib = new PartLibrary();

	static HeldGroup hold(string part) => hold(part, new Orientation());
	static HeldGroup hold(string part, Orientation rot) {
		var g = new HeldGroup();
		g.parts.Add(new PartInstance(0, g_lib.findPart(part), 0, new IVec3(0, 0, 0), rot, 0, 0, 0));
		g.normalize(g_lib);
		return g;
	}

	static RayHit groundAt(double x, double z) {
		var h = new RayHit();
		h.part = kGround;
		h.point = new DVec3(x, 0, z);
		h.face = Dir.PosY;
		return h;
	}

	static bool placeAt(Scene s, HeldGroup g, RayHit h) {
		PlacementTry t = null;
		return placeAt(s, g, h, ref t);
	}
	static bool placeAt(Scene s, HeldGroup g, RayHit h, ref PlacementTry @out) {
		PlacementTry t = findPlacement(s, g, h, new PlacerOptions());
		@out = t;
		if (!t.valid) return false;
		foreach (PartInstance p0 in placedParts(g, t.offset)) {
			PartInstance p = p0;
			p.id = s.allocateId();
			if (!s.addPart(p, new PlacementOptions())) return false;
		}
		return true;
	}

	static void testGroundAndStacking() {
		var s = new Scene(g_lib);
		HeldGroup b = hold("pb:brick_2x4");
		PlacementTry t = null;
		CHECK(placeAt(s, b, groundAt(42, 37), ref t));
		CHECK(s.partCount() == 1);
		PartInstance first = s.parts()[0];
		CHECK(first.pos.y == 0);
		// The brick lands under the mouse: the point is inside its footprint.
		TickBox fb = s.worldBounds(first);
		CHECK(fb.min.x <= 42 && 42 <= fb.max.x && fb.min.z <= 37 && 37 <= fb.max.z);
		CHECK(fb.min.x % 10 == 0 && fb.min.z % 10 == 0);  // on the stud grid

		// Pointing at its top face stacks a plate on it.
		var top = new RayHit();
		top.part = first.id;
		top.point = new DVec3(fb.min.x + 5, fb.max.y, fb.min.z + 5);
		top.face = Dir.PosY;
		HeldGroup plate = hold("pb:plate_1x2");
		CHECK(placeAt(s, plate, top));
		CHECK(s.partCount() == 2);
		CHECK(s.parts()[1].pos.y == fb.max.y);
		CHECK(s.connectionsOf(s.parts()[1].id).Count != 0);

		// Pointing under it hangs a brick below (its studs into the anti-studs), even though the ground is right there.
		// The brick above is on the ground, so there is no room: the placer must say why rather than place it.
		RayHit under = top;
		under.point.y = 0;
		under.face = Dir.NegY;
		PlacementTry ut = findPlacement(s, hold("pb:brick_1x1"), under, new PlacerOptions());
		CHECK(!ut.valid || ut.offset.y >= 0);
	}

	static void testTurnAndLeadCycle() {
		var s = new Scene(g_lib);
		HeldGroup b = hold("pb:brick_1x4");
		b.turn(Orientation.yaw(1));
		b.normalize(g_lib);
		TickBox gb = b.bounds(g_lib);
		CHECK(gb.size().x == 40 && gb.size().z == 10);  // 1 x 4 runs along Z; a quarter turn lays it along X
		var o = new PlacerOptions();
		PlacementTry t0 = findPlacement(s, b, groundAt(5, 5), o);
		o.leadCycle = 1;
		PlacementTry t1 = findPlacement(s, b, groundAt(5, 5), o);
		CHECK(t0.valid && t1.valid);
		CHECK(t0.leadsForDir == 4);
		CHECK(!(t0.offset == t1.offset));  // Tab moves which stud of the brick sits under the mouse
	}

	static void testBlockedAndGroups() {
		var s = new Scene(g_lib);
		HeldGroup b = hold("pb:brick_2x2");
		CHECK(placeAt(s, b, groundAt(5, 5)));
		TickBox fb = s.worldBounds(s.parts()[0]);
		// A second brick at the same ground spot can't overlap: the placer finds the next free spot instead.
		PlacementTry t = null;
		CHECK(placeAt(s, b, groundAt(5, 5), ref t));
		CHECK(s.partCount() == 2);
		TickBox sb = s.worldBounds(s.parts()[1]);
		CHECK(sb.min.y == fb.max.y || sb.min.x >= fb.max.x || sb.max.x <= fb.min.x || sb.min.z >= fb.max.z ||
		      sb.max.z <= fb.min.z);

		// A group (copied from the scene) moves as one.
		var g = new HeldGroup();
		g.parts = copyList(s.parts());
		for (int i = 0; i < g.parts.Count; ++i) {
			PartInstance p = g.parts[i];
			p.id = 0;
			g.parts[i] = p;
		}
		g.normalize(g_lib);
		CHECK(g.connectors(g_lib).Count > 0);
		CHECK(placeAt(s, g, groundAt(205, 205)));
		CHECK(s.partCount() == 4);

		// Moving parts: ignoring them lets the group go where it already is.
		var moving = new List<PartId> { s.parts()[2].id, s.parts()[3].id };
		var m = new HeldGroup();
		foreach (PartId id in moving)
			if (s.find(id) is PartInstance p) m.parts.Add(p);
		CHECK(m.parts.Count == 2);
		var mo = new PlacerOptions();
		mo.ignore = moving;
		CHECK(checkGroup(s, m, new IVec3(0, 0, 0), mo));
		CHECK(!checkGroup(s, m, new IVec3(0, 0, 0), new PlacerOptions()));
	}

	static void testWalker() {
		// A floor at y = 0, a wall from x = 3, and a low step (0.32 m) from z = 3 on.
		static bool solid(DVec3 lo, DVec3 hi, ref double top) {
			bool hit = false;
			double t = -1e9;
			void box(DVec3 a, DVec3 b) {
				if (lo.x < b.x && a.x < hi.x && lo.y < b.y && a.y < hi.y && lo.z < b.z && a.z < hi.z) {
					hit = true;
					t = max(t, b.y);
				}
			}
			box(new DVec3(-50, -1, -50), new DVec3(50, 0, 50));
			box(new DVec3(3, 0, -50), new DVec3(4, 5, 50));
			box(new DVec3(-50, 0, 3), new DVec3(2, 0.32, 40));
			if (hit) top = t;
			return hit;
		}
		var w = new Walker();
		w.pos = new DVec3(0, 0.5, 0);
		var none = new WalkInput();
		for (int i = 0; i < 60; ++i) w.step(none, 1 / 60.0f, solid);
		CHECK(w.grounded && abs(w.pos.y) < 0.01);  // fell onto the floor
		// Walk along +x (yaw pi/2) into the wall: stopped short of it.
		w.yaw = 1.5707963f;
		var fwd = new WalkInput();
		fwd.forward = 1;
		for (int i = 0; i < 120; ++i) w.step(fwd, 1 / 60.0f, solid);
		CHECK(w.pos.x > 2.6 && w.pos.x < 3 - Walker.kHalfWidth + 1e-3);
		// Sprint is faster than walking; sneaking slower.
		double distance(WalkInput @in) {
			var t = new Walker();
			t.pos = new DVec3(0, 0.0001, -20);
			t.grounded = true;
			for (int i = 0; i < 120; ++i) t.step(@in, 1 / 60.0f, solid);
			return t.pos.z + 20;
		}
		WalkInput sprint = fwd, sneak = fwd;
		sprint.sprint = true;
		sneak.sneak = true;
		double dWalk = distance(fwd), dSprint = distance(sprint), dSneak = distance(sneak);
		CHECK(dSprint > dWalk * 1.3 && dSneak < dWalk * 0.6 && dWalk > 6);
		// Walking into the low step climbs it.
		var s = new Walker();
		s.pos = new DVec3(0, 0.0001, 1);
		for (int i = 0; i < 120; ++i) s.step(fwd, 1 / 60.0f, solid);
		CHECK(s.pos.z > 3.2 && s.pos.y > 0.3);
		// A jump leaves the ground and comes back.
		var j = new Walker();
		j.pos = new DVec3(-5, 0.0001, -5);
		for (int i = 0; i < 5; ++i) j.step(none, 1 / 60.0f, solid);
		var jump = new WalkInput();
		jump.jump = true;
		CHECK(j.step(jump, 1 / 60.0f, solid));
		double peak = 0;
		for (int i = 0; i < 90; ++i) {
			j.step(none, 1 / 60.0f, solid);
			peak = max(peak, j.pos.y);
		}
		CHECK(peak > 0.8 && peak < 1.3 && j.grounded);
		// Flying: no gravity; Jump rises, Sneak sinks, landing doesn't end it.
		j.setFlying(true);
		for (int i = 0; i < 60; ++i) j.step(none, 1 / 60.0f, solid);
		CHECK(j.flying && j.pos.y < 0.01 + 1e-3);
		for (int i = 0; i < 60; ++i) j.step(jump, 1 / 60.0f, solid);
		CHECK(j.pos.y > 4);
		double high = j.pos.y;
		for (int i = 0; i < 60; ++i) j.step(none, 1 / 60.0f, solid);
		CHECK(abs(j.pos.y - high) < 0.6);  // hovers
		var down = new WalkInput();
		down.sneak = true;
		for (int i = 0; i < 240; ++i) j.step(down, 1 / 60.0f, solid);
		CHECK(j.flying && j.pos.y < 0.01);
		// Swimming, in water below y = 0 over a bed 6 m down.
		static bool bed(DVec3 lo, DVec3 hi, ref double top) {
			if (lo.y < -6 && hi.y > -7) {
				top = -6;
				return true;
			}
			return false;
		}
		static bool wet(DVec3 p) => p.y < 0;
		// With the surface known, a swimmer floats with the head out...
		var f = new Walker();
		f.pos = new DVec3(0, -3, 0);
		f.waterSurface = 0.1;
		for (int i = 0; i < 300; ++i) f.step(none, 1 / 60.0f, bed, wet);
		CHECK(f.swimming && abs(f.pos.y - (0.1 - Walker.kFloatDepth)) < 0.05);
		CHECK(f.eye(false).y > 0.1 + 0.25);
		// ...rides up on a crest, still swimming though the chest is above sea level...
		f.waterSurface = 0.45;
		for (int i = 0; i < 120; ++i) f.step(none, 1 / 60.0f, bed, wet);
		CHECK(f.swimming && abs(f.pos.y - (0.45 - Walker.kFloatDepth)) < 0.08);
		// ...and dives with Sneak.
		for (int i = 0; i < 60; ++i) f.step(down, 1 / 60.0f, bed, wet);
		CHECK(f.swimming && f.pos.y < 0.45 - Walker.kFloatDepth - 0.8);
		// A current carries a swimmer along with it, but not someone walking on dry land.
		var c = new Walker();
		c.pos = new DVec3(0, -1.2, 0);
		c.waterSurface = 0;
		c.drift = new DVec3(1.0, 0, 0);
		for (int i = 0; i < 120; ++i) c.step(none, 1 / 60.0f, bed, wet);
		CHECK(abs(c.pos.x - 2.0) < 0.15 && abs(c.pos.z) < 1e-6);
		var g = new Walker();
		g.pos = new DVec3(0, 0.0001, -20);
		g.drift = new DVec3(1.0, 0, 0);
		for (int i = 0; i < 60; ++i) g.step(none, 1 / 60.0f, solid, wet);
		CHECK(abs(g.pos.x) < 1e-6);
		// Without a surface (the editor's water), the old slow sink.
		var o = new Walker();
		o.pos = new DVec3(0, -3, 0);
		for (int i = 0; i < 60; ++i) o.step(none, 1 / 60.0f, bed, wet);
		CHECK(o.swimming && o.pos.y < -3.2);
	}

	public static void Run() {
		string errors = "";
		g_lib = new PartLibrary();
		if (!g_lib.loadPack("data", ref errors)) {
			Console.Write(sprintf("can't load data: %s\n", errors));
			CHECK(false);
			return;
		}
		testGroundAndStacking();
		testTurnAndLeadCycle();
		testBlockedAndGroups();
		testWalker();
	}
}
