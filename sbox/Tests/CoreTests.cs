// tests/core_tests.cpp: the brick lattice (src/core/Lattice.hpp).
using PolyBrick;

static class CoreTests {
	static bool near(double a, double b) => fabs(a - b) < 1e-9;

	static void testUnits() {
		CHECK(near(kToyTickMm * kTicksPerStud, 8.0));   // toy stud pitch
		CHECK(near(kToyTickMm * kTicksPerPlate, 3.2));  // toy plate height
		CHECK(near(kStudM, 0.30));
		CHECK(near(kPlateM, 0.12));
		CHECK(near(kPlateM * kPlatesPerBrick, 0.36));
		// Stud centres (half a stud in from an edge) and half-stud offsets are whole ticks.
		CHECK(kTicksPerStud % 2 == 0);
		// Two studs are exactly five plates: the step that makes sideways building line up.
		CHECK(2 * kTicksPerStud == 5 * kTicksPerPlate);

		DVec3 m = toMeters(ticksOf(new Cell(1, 1, 1)));
		CHECK(near(m.x, 0.30) && near(m.y, 0.12) && near(m.z, 0.30));
		CHECK((nearestTick(new DVec3(0.30, -0.12, 0.014)) == new IVec3(10, -4, 0)));
		CHECK((nearestTick(new DVec3(-0.031, 0.031, 0.016)) == new IVec3(-1, 1, 1)));
	}

	static void testFloorDivision() {
		CHECK(floorDiv(7, 5) == 1 && floorMod(7, 5) == 2);
		CHECK(floorDiv(-7, 5) == -2 && floorMod(-7, 5) == 3);
		CHECK(floorDiv(-5, 5) == -1 && floorMod(-5, 5) == 0);
		CHECK(floorDiv(0, 5) == 0 && floorMod(0, 5) == 0);
		for (long a = -200; a <= 200; ++a)
			foreach (long b in new long[] { 2, 5, 64 }) {
				long q = floorDiv(a, b), r = floorMod(a, b);
				CHECK(q * b + r == a && r >= 0 && r < b);
			}
	}

	static void testCellsAndSections() {
		// Tick <-> cell: every tick inside a cell maps back to that cell.
		for (long x = -12; x <= 12; ++x)
			for (long y = -6; y <= 6; ++y) {
				var c = new Cell(x, y, -x);
				IVec3 t = ticksOf(c);
				CHECK(cellContaining(t) == c);
				CHECK(cellContaining(t + new IVec3(kTicksPerStud - 1, kTicksPerPlate - 1, kTicksPerStud - 1)) == c);
			}

		// Cell <-> section + local, including negative coordinates and section edges.
		foreach (long v in new long[] { -129, -128, -65, -64, -63, -1, 0, 1, 63, 64, 65, 1000000007 }) {
			var c = new Cell(v, -v, v / 3);
			SectionCoord s = sectionOf(c);
			LocalCell l = localOf(c);
			CHECK(l.x >= 0 && l.x < kSectionCells && l.y >= 0 && l.y < kSectionCells && l.z >= 0 && l.z < kSectionCells);
			CHECK(cellOf(s, l) == c);
		}
		CHECK((sectionOf(new Cell(-1, 0, 64)) == new SectionCoord(-1, 0, 1)));
		CHECK((localOf(new Cell(-1, 0, 64)) == new LocalCell(63, 0, 0)));

		// Local indices cover 0 .. 64^3 - 1 once each, with one Y layer contiguous.
		var seen = new SortedSet<int>();
		for (int y = 0; y < kSectionCells; y += 7)
			for (int z = 0; z < kSectionCells; ++z)
				for (int x = 0; x < kSectionCells; ++x) seen.Add(localIndex(new LocalCell(x, y, z)));
		CHECK(size(seen) == (int)(10 * kSectionCells * kSectionCells));
		CHECK(localIndex(new LocalCell(0, 0, 0)) == 0);
		CHECK(localIndex(new LocalCell(63, 63, 63)) == kSectionCells * kSectionCells * kSectionCells - 1);
		CHECK(localIndex(new LocalCell(0, 1, 0)) == kSectionCells * kSectionCells);
	}

	static void testOrientations() {
		var probe = new IVec3(1, 20, 300);  // distinct magnitudes, so each rotation moves it somewhere different
		var images = new SortedSet<(long, long, long)>();
		int upright = 0;
		for (int i = 0; i < Orientation.kCount; ++i) {
			Orientation o = Orientation.fromIndex(i);
			CHECK(o.index() == i);
			IVec3 p = o.apply(probe);
			images.Add((p.x, p.y, p.z));
			CHECK(o * o.inverse() == new Orientation());
			CHECK(o.inverse() * o == new Orientation());
			if (o.upright()) ++upright;
			for (int j = 0; j < Orientation.kCount; ++j) {
				Orientation b = Orientation.fromIndex(j);
				CHECK((o * b).apply(probe) == o.apply(b.apply(probe)));  // closed under composition, in the right order
			}
		}
		CHECK(size(images) == 24);  // all 24 are different rotations
		CHECK(upright == 4);         // only the four yaw turns keep the top up
		CHECK(new Orientation().apply(probe) == probe);

		// Right-handed quarter turns.
		CHECK((Orientation.about(Axis.Y, 1).apply(new IVec3(0, 0, 1)) == new IVec3(1, 0, 0)));
		CHECK((Orientation.about(Axis.X, 1).apply(new IVec3(0, 1, 0)) == new IVec3(0, 0, 1)));
		CHECK((Orientation.about(Axis.Z, 1).apply(new IVec3(1, 0, 0)) == new IVec3(0, 1, 0)));
		foreach (Axis a in new[] { Axis.X, Axis.Y, Axis.Z }) {
			CHECK(Orientation.about(a, 4) == new Orientation());
			CHECK(Orientation.about(a, -1) == Orientation.about(a, 3));
			CHECK(Orientation.about(a, 1) * Orientation.about(a, 1) == Orientation.about(a, 2));
		}
		for (int q = 0; q < 4; ++q) CHECK(Orientation.yaw(q).upright());
		CHECK(!Orientation.about(Axis.X, 1).upright());
	}

	static void testPlacement() {
		// A 1 x 2 brick: 1 stud wide, 3 plates tall, 2 studs deep.
		TickBox brick = partBox(1, 2, kPlatesPerBrick);
		CHECK((brick.size() == new IVec3(10, 12, 20)));

		// Turned a quarter about Y: footprint swaps, height stays.
		TickBox yawed = place(brick, Orientation.yaw(1), new IVec3(0, 0, 0));
		CHECK((yawed.size() == new IVec3(20, 12, 10)));

		// Tipped onto its side about X: now 2 studs tall (20 ticks = 5 plates) and 3 plates deep. Still whole ticks.
		TickBox tipped = place(brick, Orientation.about(Axis.X, 1), new IVec3(100, 0, 0));
		CHECK((tipped.size() == new IVec3(10, 20, 12)));
		CHECK(tipped.min.x == 100);
		CHECK(tipped.size().y % kTicksPerPlate == 0);  // its height is a whole number of plates

		// Moving the result keeps its size.
		TickBox moved = place(brick, Orientation.yaw(3), new IVec3(-7, 4, 9));
		CHECK((moved.size() == new IVec3(20, 12, 10)));

		// A part placed back with the inverse turn comes back where it started.
		Orientation o = Orientation.about(Axis.Z, 1) * Orientation.yaw(1);
		TickBox there = place(brick, o, new IVec3(0, 0, 0));
		TickBox back = place(there, o.inverse(), new IVec3(0, 0, 0));
		CHECK(back == brick);
	}

	public static void Run() {
		CHECK(Orientation.yaw(4) == new Orientation());
		CHECK(Orientation.yaw(1).apply(new IVec3(1, 0, 0)) == new IVec3(0, 0, -1));
		CHECK(floorDiv(-1, 64) == -1 && floorMod(-1, 64) == 63);
		testUnits();
		testFloorDivision();
		testCellsAndSections();
		testOrientations();
		testPlacement();
	}
}
