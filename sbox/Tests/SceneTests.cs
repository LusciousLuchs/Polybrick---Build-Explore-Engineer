// tests/scene_tests.cpp: the construction model (src/core/assembly/Scene).
using PolyBrick;

static class SceneTests {
	static PartLibrary g_lib = new PartLibrary();

	static PartIndex P(string id) {
		PartIndex i = g_lib.findPart(id);
		if (i == kNoPart) Console.WriteLine("missing part " + id);
		return i;
	}

	static PlacementOptions opts(bool requireConnection) => new PlacementOptions { requireConnection = requireConnection };

	// Adds a part with the next id; returns its id, or 0 if it was refused.
	static PartId add(Scene s, string part, IVec3 pos, Orientation rot = default, bool requireConnection = true) {
		var p = new PartInstance(s.nextId(), P(part), 0, pos, rot, 0, 0, 0);
		string why = "";
		if (!s.addPart(p, opts(requireConnection), ref why)) return 0;
		return p.id;
	}
	static IVec3 V(long x, long y, long z) => new IVec3(x, y, z);

	static int groundLinks(Scene s, PartId id) {
		int n = 0;
		foreach (Connection c in s.connectionsOf(id)) n += c.b == kGround ? 1 : 0;
		return n;
	}

	static void testStacking() {
		var s = new Scene(g_lib);
		PartId a = add(s, "pb:brick_2x4", V(0, 0, 0));
		CHECK(a != 0);
		CHECK(groundLinks(s, a) == 8);

		// Not on the stud grid: the ground's studs would go through it.
		PlacementResult off = s.evaluate(new Placement(P("pb:brick_2x4"), 0, V(103, 0, 0)));
		CHECK(!off.valid);
		CHECK(off.blockers.Count == 1 && off.blockers[0] == kGround);

		// Exactly on top: 8 studs into 8 anti-studs.
		PartId b = add(s, "pb:brick_2x4", V(0, 12, 0));
		CHECK(b != 0);
		CHECK(s.connectionsOf(b).Count == 8);
		// One stud along: one column of four overlaps.
		PartId c = add(s, "pb:brick_2x4", V(10, 24, 0));
		CHECK(c != 0);
		CHECK(s.connectionsOf(c).Count == 4);

		// Same place twice is an intersection.
		PlacementResult dup = s.evaluate(new Placement(P("pb:brick_2x4"), 0, V(0, 12, 0)));
		CHECK(!dup.valid && dup.blockers.Contains(b));

		// Half a plate up: the studs below would go through its solid body.
		PlacementOptions loose = opts(false);
		PlacementResult half = s.evaluate(new Placement(P("pb:plate_2x2"), 0, V(0, 26, 40)), loose);
		CHECK(half.valid);  // clear of everything, floating
		PlacementResult sunk = s.evaluate(new Placement(P("pb:plate_1x1"), 0, V(10, 37, 0)), loose);
		CHECK(!sunk.valid);  // 1 tick into c's studs, not plugged in

		// A floating part needs a connection unless the caller allows it.
		PlacementResult floating = s.evaluate(new Placement(P("pb:plate_2x2"), 0, V(0, 26, 40)));
		CHECK(!floating.valid && floating.reason == "not connected to anything");

		// A tile has no studs, so nothing attaches on top of it.
		PartId t = add(s, "pb:tile_2x2", V(0, 36, 0));
		CHECK(t != 0);
		CHECK(add(s, "pb:plate_1x1", V(0, 40, 0)) == 0);

		CHECK(s.assemblyOf(b).Count == 4);  // a, b, c and the tile, joined stud to stud
		CHECK(s.connectionCount() == 8 + 8 + 4 + 2);
	}

	static void testUnderneathAndInverted() {
		var s = new Scene(g_lib);
		// A pillar holding up an overhanging plate.
		CHECK(add(s, "pb:brick_1x2", V(0, 0, 0)) != 0);
		PartId deck = add(s, "pb:plate_2x4", V(0, 12, 0));
		CHECK(deck != 0);
		// An upright plate under the overhang, held only by its studs in the deck's anti-studs.
		PartId under = add(s, "pb:plate_1x2", V(10, 8, 0));
		CHECK(under != 0);
		CHECK(s.connectionsOf(under).Count == 2);
		foreach (Connection c in s.connectionsOf(under)) CHECK(c.b == deck || c.a == deck);

		// Upside-down parts: two inverted plates plug into each other (studs pointing down into anti-studs facing up).
		Orientation flip = Orientation.about(Axis.X, 2);
		PartId top = add(s, "pb:plate_2x2", V(100, 50, 120), flip, false);
		CHECK(top != 0);
		TickBox tb = s.worldBounds(s.find(top).Value);
		CHECK((tb.min == V(100, 46, 100) && tb.max == V(120, 50, 120)));
		// An inverted plate's studs face down and its anti-studs face up, so another inverted plate can plug in
		// below it (taking its studs) or above it (giving it studs).
		PartId lower = add(s, "pb:plate_2x2", V(100, 46, 120), flip);
		CHECK(lower != 0);
		CHECK(s.connectionsOf(lower).Count == 4);
		PartId above = add(s, "pb:plate_2x2", V(100, 54, 120), flip);
		CHECK(above != 0);
		CHECK(s.connectionsOf(above).Count == 4);

		// Inverted parts can't stand on the ground: their studs would go into it.
		CHECK(add(s, "pb:plate_2x2", V(200, 4, 20), flip) == 0);
	}

	static void testSideways() {
		var s = new Scene(g_lib);
		// A brick turned onto its side (quarter turn about Z): studs now point along -X.
		Orientation side = Orientation.about(Axis.Z, 1);
		PartId wall = add(s, "pb:brick_1x4", V(100, 40, 0), side, false);
		CHECK(wall != 0);
		TickBox wb = s.worldBounds(s.find(wall).Value);
		CHECK((wb.size() == V(12, 10, 40)));
		var wcs = new List<WorldConnector>();
		s.worldConnectors(s.find(wall).Value, wcs);
		int sideStuds = 0;
		foreach (WorldConnector w in wcs) sideStuds += w.dir == Dir.NegX ? 1 : 0;
		CHECK(sideStuds == 4);

		// A plate turned the same way plugs onto those side studs: whole ticks, exact connections.
		PartId plate = add(s, "pb:plate_1x4", V(88, 40, 0), side);
		CHECK(plate != 0);
		CHECK(s.connectionsOf(plate).Count == 4);
		TickBox pb_ = s.worldBounds(s.find(plate).Value);
		CHECK(pb_.max.x == wb.min.x);  // flush against the brick's stud face
	}

	static void testAllOrientations() {
		var s = new Scene(g_lib);
		ulong empty = s.stateHash();
		PlacementOptions loose = opts(false);
		for (int i = 0; i < g_lib.partCount(); ++i)
			for (int o = 0; o < Orientation.kCount; ++o) {
				var p = new PartInstance(s.nextId(), (PartIndex)i, 0, V(0, 1000, 0), Orientation.fromIndex(o), 0, 0, 0);
				bool added = s.addPart(p, loose);
				CHECK(added);
				if (!added) continue;
				CHECK(s.removePart(p.id));
			}
		CHECK(s.partCount() == 0 && s.connectionCount() == 0);
		CHECK(s.stateHash() == empty);
		// Indexes are empty again: a part fits where every other one was.
		CHECK(s.evaluate(new Placement(P("pb:brick_2x8"), 0, V(0, 1000, 0)), loose).valid);
	}

	static void testRemoveAndEvents() {
		var s = new Scene(g_lib);
		PartId a = add(s, "pb:brick_2x2", V(0, 0, 0));
		PartId b = add(s, "pb:brick_2x2", V(0, 12, 0));
		s.takeEvents();
		CHECK(s.removePart(a));
		CHECK(!s.removePart(a));
		CHECK(s.connectionsOf(b).Count == 0);  // b now floats; connections to a are gone
		CHECK(s.connectionCount() == 0);
		var ev = s.takeEvents();
		CHECK(ev.Count == 1 && ev[0].type == EventType.PartRemoved && ev[0].part == a);
		// a's spot is free again, and a new part there reconnects to b from below.
		PartId c = add(s, "pb:brick_2x2", V(0, 0, 0));
		CHECK(c != 0);
		CHECK(s.connectionsOf(c).Count == 8);  // 4 to the ground, 4 up into b
		CHECK(s.setColor(c, 3));
		CHECK(s.find(c).Value.color == 3);
	}

	static void testRaycast() {
		var s = new Scene(g_lib);
		PartId a = add(s, "pb:brick_2x4", V(0, 0, 0));
		var h = new RayHit();
		DVec3 D(double x, double y, double z) => new DVec3(x, y, z);
		CHECK(s.raycast(D(5, 100, 5), D(0, -1, 0), ref h));
		CHECK(h.part == a && h.face == Dir.PosY && fabs(h.point.y - 12) < 1e-9);
		CHECK(s.raycast(D(50, 100, 5), D(0, -1, 0), ref h));
		CHECK(h.part == kGround && fabs(h.point.y) < 1e-9);
		CHECK(s.raycast(D(-50, 6, 5), D(1, 0, 0), ref h));
		CHECK(h.part == a && h.face == Dir.NegX && fabs(h.point.x) < 1e-9);
		PartId[] ignore = { a };
		CHECK(s.raycast(D(5, 100, 5), D(0, -1, 0), ref h, ignore));
		CHECK(h.part == kGround);
		CHECK(!s.raycast(D(5, 100, 5), D(0, 1, 0), ref h));
		// A limit: nothing beyond it, part or ground (the brick's top is 88 ticks below, the ground 100).
		CHECK(s.raycast(D(5, 100, 5), D(0, -1, 0), ref h, null, 90) && h.part == a);
		CHECK(!s.raycast(D(5, 100, 5), D(0, -1, 0), ref h, null, 80));
		CHECK(s.raycast(D(50, 100, 5), D(0, -1, 0), ref h, null, 101) && h.part == kGround);
		CHECK(!s.raycast(D(50, 100, 5), D(0, -1, 0), ref h, null, 99));
	}

	static void testStateHash() {
		Scene s1 = new Scene(g_lib), s2 = new Scene(g_lib);
		add(s1, "pb:brick_2x4", V(0, 0, 0));
		add(s1, "pb:plate_2x2", V(0, 12, 0));
		// Same parts with the same ids, added in the other order (the plate floats until the brick arrives).
		s2.addPart(new PartInstance(2, P("pb:plate_2x2"), 0, V(0, 12, 0)), opts(false));
		s2.addPart(new PartInstance(1, P("pb:brick_2x4"), 0, V(0, 0, 0)), opts(true));
		CHECK(s1.stateHash() == s2.stateHash());
		s2.setColor(2, 5);
		CHECK(s1.stateHash() != s2.stateHash());
	}

	public static void Run() {
		string errors = "";
		g_lib = new PartLibrary();
		if (!g_lib.loadPack("data", ref errors)) {
			Console.Write(errors);
			CHECK(false);
			return;
		}
		testStacking();
		testUnderneathAndInverted();
		testSideways();
		testAllOrientations();
		testRemoveAndEvents();
		testRaycast();
		testStateHash();
	}
}
