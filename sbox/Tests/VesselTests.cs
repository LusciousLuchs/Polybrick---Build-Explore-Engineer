// tests/vessel_tests.cpp: vessels (src/survival/Vessel): brick hulls float at the right depth, flood through holes,
// row, steer, sail, anchor and rest on the bottom. On a calm, flat sea unless a test says otherwise. Run from the
// repository root.
using PolyBrick;
using static PolyBrick.survival;

static class VesselTests {
	static PartLibrary g_parts = new PartLibrary();

	static void printf(string fmt, params object[] a) => Console.Write(sprintf(fmt, a));

	// The sea and sky for a test: a flat sea at y = 0, the bottom `depth` metres down (or a shape of its own), wind and
	// current as set.
	sealed class TestEnv : VesselEnv {
		public double depth = 30;
		public Func<double, double, double> bottom;
		public DVec3 windV, currentV;
		public override void water(double x, double z, ref float swell, ref DVec3 current) {
			swell = 0;
			current = currentV;
		}
		public override double surface(double x, double z, double t, float swell) => 0;
		public override double ground(double x, double z, double nearY) => bottom != null ? bottom(x, z) : -depth;
		public override bool blocked(DVec3 p) => false;
		public override DVec3 wind(double t) => windV;
	}

	static PartIndex part(string id) {
		PartIndex p = g_parts.findPart(id);
		if (p == kNoPart) printf("missing part %s\n", id);
		return p;
	}

	static bool put(Vessel v, string id, IVec3 pos, Orientation rot = default, string mat = "pb:wood") {
		var p = new PartInstance();
		p.id = v.scene().allocateId();
		p.def = part(id);
		p.pos = pos;
		p.rot = rot;
		p.material = g_parts.findMaterial(mat);
		var opt = new PlacementOptions();
		opt.requireConnection = false;
		string why = "";
		bool ok = v.scene().addPart(p, opt, ref why);
		if (!ok) printf("  can't put %s at %lld %lld %lld: %s\n", id, pos.x, pos.y, pos.z, why);
		return ok;
	}

	// An open boat `w` studs wide (x) and `l` long (z, the bow at +z): a floor of 1 x 1 plates and walls `bricks` bricks
	// high. `hole`: leave the floor's middle plate out. Its floor's underside is at y = 0 in its lattice.
	struct Boat {
		public int w, l, bricks;
		public Boat(int w, int l, int bricks) { this.w = w; this.l = l; this.bricks = bricks; }
		public readonly long top() => kTicksPerPlate + bricks * 3 * kTicksPerPlate;  // the gunwale, in ticks
	}

	static Boat buildBoat(Vessel v, int w, int l, int bricks, bool hole = false, string mat = "pb:wood") {
		for (int x = 0; x < w; ++x)
			for (int z = 0; z < l; ++z) {
				if (hole && x == w / 2 && z == l / 2) continue;
				CHECK(put(v, "pb:plate_1x1", new IVec3(x * 10, 0, z * 10), default, mat));
			}
		for (int b = 0; b < bricks; ++b)
			for (int x = 0; x < w; ++x)
				for (int z = 0; z < l; ++z)
					if (x == 0 || z == 0 || x == w - 1 || z == l - 1) CHECK(put(v, "pb:brick_1x1", new IVec3(x * 10, 4 + b * 12, z * 10), default, mat));
		return new Boat(w, l, bricks);
	}

	// A rudder on the middle of the stern, and an oar on each side wall halfway along.
	static void fitOut(Vessel v, Boat b, bool oars = true) {
		long y = b.top();
		CHECK(put(v, "pb:rudder", new IVec3((b.w / 2) * 10, y - 30, -20)));
		if (oars) {
			CHECK(put(v, "pb:oar", new IVec3((b.w - 1) * 10 - 20, y - 27, (b.l / 2) * 10)));                // port (+x), out to +x
			CHECK(put(v, "pb:oar", new IVec3(30, y - 27, (b.l / 2) * 10 + 10), Orientation.yaw(2)));      // starboard, out to -x
		}
	}

	static void run(Vessel v, VesselEnv env, double seconds, ref double t) {
		for (double end = t + seconds; t < end; t += 1.0 / 60) v.step(1.0f / 60, t, env);
	}

	static double bottomY(Vessel v) => v.toWorld(new DVec3(0, 0, 0)).y;

	static VesselLoad[] one(VesselLoad l) => new[] { l };

	static void testFloats() {
		var v = new Vessel(g_parts);
		Boat b = buildBoat(v, 4, 8, 2);
		v.rebuild();
		CHECK(v.stats().massKg > 100 && v.stats().massKg < 1000);
		CHECK(v.stats().displacementKg > v.stats().massKg * 2);
		var env = new TestEnv();
		double t = 0;
		run(v, env, 25, ref t);
		// Floating level, as deep as its weight: mass / (water density x the floor's area).
		double area = b.w * b.l * kStudM * kStudM;
		double draft = v.stats().massKg / (Vessel.kWaterDensity * area);
		printf("  boat %.0f kg, draft %.3f m (expected %.3f), floods %.2f\n", v.stats().massKg, -bottomY(v), draft, v.flooded());
		CHECK(fabs(-bottomY(v) - draft) < 0.2 * draft + 0.01);
		CHECK(hypot(v.vel.x, v.vel.y, v.vel.z) < 0.05);
		CHECK(v.dirToWorld(new DVec3(0, 1, 0)).y > 0.99);
		CHECK(v.flooded() < 0.01);
		CHECK(!v.aground());
	}

	static void testHoleFloods() {
		// A shallow boat (walls one brick high) with 200 kg aboard: water comes in through a hole in the floor up to the
		// level outside, so it sits lower than the same boat whole.
		var env = new TestEnv();
		env.depth = 5;
		double[] drafts = new double[2];
		float[] flooded = new float[2];
		for (int holed = 0; holed < 2; ++holed) {
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 4, 8, 1, holed != 0);
			v.rebuild();
			var load = new VesselLoad(v.toWorld(new DVec3(b.w * kStudM / 2, kPlateM, b.l * kStudM / 2)), 200);
			double t = 0;
			float early = 0;
			for (int i = 0; i < 60 * 30; ++i, t += 1.0 / 60) {
				VesselLoad l = load;
				l.pos = v.toWorld(new DVec3(b.w * kStudM / 2, kPlateM, b.l * kStudM / 2));
				v.step(1.0f / 60, t, env, one(l));
				if (i == 60 * 2) early = v.flooded();
			}
			drafts[holed] = -bottomY(v);
			flooded[holed] = v.flooded();
			printf("  %s with 200 kg aboard: floor %.3f m under, flooded %.2f (%.2f after 2 s)\n", holed != 0 ? "holed" : "whole",
			       drafts[holed], flooded[holed], early);
			if (holed != 0) CHECK(early < flooded[holed]);
		}
		CHECK(flooded[0] < 0.01f && flooded[1] > 0.15f);
		CHECK(drafts[1] > drafts[0] + 0.02);
		// With 750 kg aboard the whole boat still floats; holed, it goes down.
		for (int holed = 0; holed < 2; ++holed) {
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 4, 8, 1, holed != 0);
			v.rebuild();
			double t = 0;
			for (int i = 0; i < 60 * 40; ++i, t += 1.0 / 60) {
				var l = new VesselLoad(v.toWorld(new DVec3(b.w * kStudM / 2, kPlateM, b.l * kStudM / 2)), 750);
				v.step(1.0f / 60, t, env, one(l));
			}
			printf("  %s with 750 kg aboard: floor at %.2f m, aground %d\n", holed != 0 ? "holed" : "whole", bottomY(v), v.aground() ? 1 : 0);
			CHECK(v.aground() == (holed != 0));
		}
	}

	static void testStoneSinks() {
		var v = new Vessel(g_parts);
		for (int y = 0; y < 3; ++y) CHECK(put(v, "pb:brick_2x2", new IVec3(0, y * 12, 0), default, "pb:stone"));
		v.rebuild();
		var env = new TestEnv();
		env.depth = 6;
		double t = 0;
		run(v, env, 15, ref t);
		printf("  a stone pillar: %.0f kg, rests at %.2f m on a bottom at -6 m\n", v.stats().massKg, bottomY(v));
		CHECK(v.aground());
		CHECK(fabs(bottomY(v) + 6) < 0.12);
	}

	static void testRowing() {
		var v = new Vessel(g_parts);
		Boat b = buildBoat(v, 4, 8, 2);
		fitOut(v, b);
		v.rebuild();
		CHECK(v.stats().oars == 2 && v.stats().rudders == 1);
		CHECK((v.forwardLocal().z == 1 && v.forwardLocal().x == 0));
		var env = new TestEnv();
		double t = 0;
		run(v, env, 5, ref t);
		DVec3 start = v.middle();
		v.helm.row = 1;
		run(v, env, 30, ref t);
		DVec3 end = v.middle();
		printf("  rowing: %.2f m/s, %.1f m forward, %.1f m sideways, heading %.3f\n", v.speed(), end.z - start.z,
		       end.x - start.x, v.heading());
		CHECK(v.speed() > 2.2 && v.speed() < 4);
		CHECK(end.z - start.z > 60);
		CHECK(fabs(end.x - start.x) < 5);
		CHECK(fabs(v.heading()) < 0.2);
		// Easy oars: it glides to a stop.
		v.helm.row = 0;
		run(v, env, 30, ref t);
		CHECK(fabs(v.speed()) < 0.3);

		// Backing water goes astern.
		v.helm.row = -1;
		run(v, env, 10, ref t);
		CHECK(v.speed() < -0.5);
	}

	static void testSteering() {
		foreach (int dir in new[] { 1, -1 }) {
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 4, 8, 2);
			fitOut(v, b);
			v.rebuild();
			var env = new TestEnv();
			double t = 0;
			v.helm.row = 1;
			run(v, env, 8, ref t);
			v.helm.rudder = (float)dir;
			run(v, env, 6, ref t);
			printf("  tiller %+d: heading %.2f rad after 6 s\n", dir, v.heading());
			// Starboard (+1) turns right: the heading falls; port turns left.
			CHECK(v.heading() * dir < -0.3);
		}
		{
			// With no way on, the oars turn it on the spot: one side pulls, the other backs water.
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 4, 8, 2);
			fitOut(v, b);
			v.rebuild();
			var env = new TestEnv();
			double t = 0;
			DVec3 start = v.middle();
			v.helm.rudder = 1;
			run(v, env, 2, ref t);
			DVec3 end = v.middle();
			printf("  turning on the spot: heading %.2f after 2 s, moved %.2f m\n", v.heading(), hypot(end.x - start.x, end.z - start.z));
			CHECK(v.heading() < -0.3);
			CHECK(hypot(end.x - start.x, end.z - start.z) < 2.5);
		}
	}

	static void testSailing() {
		// A sail on a mast in the middle; the wind at 8 m/s.
		foreach (var c in new (string name, DVec3 wind, double minAhead, double maxAhead)[] {
			         ("running", new DVec3(0, 0, 8), 60, 1e9), ("beam reach", new DVec3(8, 0, 0), 40, 1e9),
			         ("into the wind", new DVec3(0, 0, -8), -1e9, 0.5) }) {
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 4, 10, 2);
			fitOut(v, b, false);
			CHECK(put(v, "pb:mast", new IVec3(10, 4, 40)));
			CHECK(put(v, "pb:sail", new IVec3(10 + 5 - 32, 4 + 116 - 74, 40)));
			v.rebuild();
			CHECK(v.stats().sails == 1 && v.stats().sailArea > 3);
			var env = new TestEnv();
			env.windV = c.wind;
			double t = 0;
			run(v, env, 3, ref t);
			DVec3 start = v.middle();
			v.helm.sails = true;
			for (double end2 = t + 40; t < end2; t += 1.0 / 60) {
				v.helm.rudder = (float)clamp(2.0 * v.heading(), -1.0, 1.0);  // hold the course: bow to +z
				v.step(1.0f / 60, t, env);
			}
			DVec3 end = v.middle();
			double ahead = end.z - start.z;
			printf("  %s: %.1f m ahead, %.1f m to the side, %.2f m/s, heeled %.2f\n", c.name, ahead, end.x - start.x,
			       v.speed(), v.dirToWorld(new DVec3(0, 1, 0)).y);
			CHECK(ahead > c.minAhead && ahead < c.maxAhead);
			CHECK(!v.capsized());
		}
		{
			// Furled, the wind does nothing.
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 4, 10, 2);
			CHECK(put(v, "pb:mast", new IVec3(10, 4, 40)));
			CHECK(put(v, "pb:sail", new IVec3(10 + 5 - 32, 4 + 116 - 74, 40)));
			v.rebuild();
			var env = new TestEnv();
			env.windV = new DVec3(0, 0, 8);
			double t = 0;
			run(v, env, 20, ref t);
			CHECK(hypot(v.vel.x, v.vel.z) < 0.05);
		}
	}

	// Left to itself, a boat with its mast a stud off the middle (the nearest it can be on a hull an even number of studs
	// wide) and a crew standing to one side runs before the wind, and a wind on the beam turns it to run before it.
	static void testSailingHandsOff() {
		foreach (DVec3 wind in new[] { new DVec3(0, 0, 8), new DVec3(8, 0, 0) }) {
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 8, 8, 3);
			fitOut(v, b, false);
			CHECK(put(v, "pb:plate_8x8", new IVec3(0, -4, 0)));  // one plate under the floor: one piece
			CHECK(put(v, "pb:mast", new IVec3(50, 4, 60)));
			CHECK(put(v, "pb:sail", new IVec3(50 + 5 - 32, 4 + 116 - 74, 60)));
			v.rebuild();
			var env = new TestEnv();
			env.windV = wind;
			double t = 0;
			run(v, env, 3, ref t);
			DVec3 start = v.middle();
			v.helm.sails = true;
			for (double end2 = t + 40; t < end2; t += 1.0 / 60) {
				var crew = new VesselLoad(v.toWorld(new DVec3(1.65, 0.12, 1.2)), 80);
				v.step(1.0f / 60, t, env, one(crew));
			}
			DVec3 end = v.middle(), d = new DVec3(end.x - start.x, 0, end.z - start.z);
			double downwind = (d.x * wind.x + d.z * wind.z) / 8;
			printf("  hands off, wind %.0f %.0f: %.1f m downwind, heading %.2f, %.2f m/s\n", wind.x, wind.z, downwind,
			       v.heading(), v.speed());
			CHECK(downwind > 40);
			// Running before it: within about 20 degrees of dead downwind.
			CHECK(cos(v.heading() - atan2(wind.x, wind.z)) > 0.94);
			CHECK(!v.capsized());
		}
	}

	static void testAnchor() {
		foreach (bool anchored in new[] { false, true }) {
			var v = new Vessel(g_parts);
			Boat b = buildBoat(v, 4, 8, 2);
			CHECK(put(v, "pb:anchor", new IVec3((b.w - 1) * 10, b.top() - 20, 30)));
			v.rebuild();
			CHECK(v.stats().anchors == 1);
			var env = new TestEnv();
			env.depth = 8;
			env.currentV = new DVec3(1.0, 0, 0);
			double t = 0;
			DVec3 h = new DVec3();
			double rope = 0;
			CHECK(v.hawse(ref h, ref rope));
			CHECK(rope >= 20);
			DVec3 start = v.middle();
			v.anchored = anchored;
			v.anchorAt = new DVec3(h.x, -env.depth, h.z);
			run(v, env, 40, ref t);
			DVec3 end = v.middle();
			double moved = hypot(end.x - start.x, end.z - start.z);
			printf("  %s in a 1 m/s current: moved %.1f m in 40 s\n", anchored ? "anchored" : "adrift", moved);
			if (anchored) CHECK(moved < 8);
			else CHECK(moved > 20);
		}
	}

	static void testGrounding() {
		{
			// Shallows 10 cm deep: it settles on the bottom rather than floating or sinking through.
			var v = new Vessel(g_parts);
			buildBoat(v, 4, 8, 2);
			v.rebuild();
			v.pos = new DVec3(0, 1, 0);
			var env = new TestEnv();
			env.depth = 0.1;
			double t = 0;
			run(v, env, 10, ref t);
			printf("  in 10 cm of water: floor at %.3f m, aground %d\n", bottomY(v), v.aground() ? 1 : 0);
			CHECK(v.aground());
			CHECK(bottomY(v) > -0.16 && bottomY(v) < -0.02);
			CHECK(hypot(v.vel.x, v.vel.y, v.vel.z) < 0.05);
		}
		{
			// Run onto a beach: it slows and stops where the bottom comes up, rather than flying up it.
			var w = new Vessel(g_parts);
			Boat b = buildBoat(w, 4, 8, 2);
			fitOut(w, b);
			w.rebuild();
			var beach = new TestEnv();
			beach.bottom = (x, z) => z < 10 ? -3.0 : -3.0 + (z - 10) * 0.15;  // shelving up from z = 10
			double t2 = 0;
			w.helm.row = 1;
			run(w, beach, 60, ref t2);
			DVec3 m = w.middle();
			printf("  rowed up the beach: stopped at z = %.1f m, floor at %.2f m, %.2f m/s\n", m.z, bottomY(w), w.speed());
			CHECK(w.aground());
			CHECK(m.z > 20 && m.z < 40);
			CHECK(fabs(w.speed()) < 0.5);
			CHECK(bottomY(w) < 1.0);
		}
	}

	static void testHeelAndRight() {
		var v = new Vessel(g_parts);
		Boat b = buildBoat(v, 4, 8, 2);
		v.rebuild();
		var env = new TestEnv();
		double t = 0;
		run(v, env, 10, ref t);
		// Someone standing on the port gunwale heels it to port.
		var crew = new VesselLoad(v.toWorld(new DVec3((b.w - 0.5) * kStudM, b.top() * kTickM, b.l * kStudM / 2)), 80);
		for (int i = 0; i < 600; ++i, t += 1.0 / 60) v.step(1.0f / 60, t, env, one(crew));
		DVec3 up = v.dirToWorld(new DVec3(0, 1, 0));
		printf("  80 kg on the port gunwale: heeled %.1f degrees\n", asin(clamp(up.x, -1.0, 1.0)) * 57.3);
		CHECK(up.x > 0.02 && up.y > 0.9);
		// Upside down: capsized, and righted again it floats.
		v.rot = quatAxisAngle(new DVec3(0, 0, 1), 3.14159);
		CHECK(v.capsized());
		v.right();
		CHECK(!v.capsized());
		CHECK(fabs(v.heading()) < 0.01);
		run(v, env, 10, ref t);
		CHECK(!v.capsized());
	}

	static void testRebuild() {
		var v = new Vessel(g_parts);
		Boat b = buildBoat(v, 4, 8, 2);
		v.rebuild();
		double before = v.stats().massKg;
		CHECK(v.stats().oars == 0 && v.stats().rudders == 0);
		fitOut(v, b);
		v.setExtras(new List<VesselExtra> { new VesselExtra(new TickBox(new IVec3(10, b.top(), 20), new IVec3(40, b.top() + 12, 40)), 60) });
		v.rebuild();
		CHECK(v.stats().oars == 2 && v.stats().rudders == 1);
		CHECK(v.stats().massKg > before + 60);
		// The rudder says which way is forward: turned round, the bow is at -z.
		var w = new Vessel(g_parts);
		buildBoat(w, 4, 8, 2);
		CHECK(put(w, "pb:rudder", new IVec3(10, b.top() - 30, 80 + 20), Orientation.yaw(2)));
		w.rebuild();
		CHECK((w.forwardLocal().z == -1));
	}

	public static void Run() {
		string errors = "";
		g_parts = new PartLibrary();
		if (!g_parts.loadPack("data", ref errors)) {
			printf("can't load data: %s\n", errors);
			CHECK(false);
			return;
		}
		testFloats();
		testHoleFloods();
		testStoneSinks();
		testRowing();
		testSteering();
		testSailing();
		testSailingHandsOff();
		testAnchor();
		testGrounding();
		testHeelAndRight();
		testRebuild();
	}
}
