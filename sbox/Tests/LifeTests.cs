// tests/life_tests.cpp: wildlife (src/life): species data, spawning by region and biome, kills and regrowth, and
// behaviours, on a flat field instead of a generated world. Run from the repository root.
using PolyBrick;
using static PolyBrick.life;

static partial class LifeTests {
	static SpeciesLibrary g_lib = new SpeciesLibrary();

	static void printf(string fmt, params object[] a) => Console.Write(sprintf(fmt, a));

	static ushort sp(string id) {
		ushort s = g_lib.find(id);
		if (s == kNoSpecies) printf("missing species %s\n", id);
		return s;
	}

	// Flat ground at y = 0 in one biome; water east of `waterX`; boxes that block.
	sealed class Field : Habitat {
		public world.Biome b = world.Biome.Grasslands;
		public double waterX = 1e9;
		public List<(DVec3, DVec3)> walls = new();
		public List<DVec3> trees = new(), bushes = new();
		public double perchHeight = 4;  // a tree's top, for birds
		public override double groundY(double x, double z) => 0;
		public override bool findPerch(DVec3 near, double radius, ref DVec3 at) {
			double best = radius;
			bool found = false;
			foreach (DVec3 p in trees) {
				double d = hypot(p.x - near.x, p.z - near.z);
				if (d < best) {
					best = d;
					at = new DVec3(p.x, perchHeight, p.z);
					found = true;
				}
			}
			return found;
		}
		public override bool water(double x, double z) => x > waterX;
		public override world.Biome biome(double x, double z) => b;
		public override bool blocked(DVec3 lo, DVec3 hi) {
			foreach (var (a, c) in walls)
				if (lo.x < c.x && a.x < hi.x && lo.y < c.y && a.y < hi.y && lo.z < c.z && a.z < hi.z) return true;
			return false;
		}
		public override bool findFood(Food f, DVec3 near, double radius, ref DVec3 at) {
			List<DVec3> list = f == Food.TallTree ? trees : bushes;
			double best = radius;
			bool found = false;
			foreach (DVec3 p in list) {
				double d = hypot(p.x - near.x, p.z - near.z);
				if (d < best) {
					best = d;
					at = p;
					found = true;
				}
			}
			return found;
		}
	}

	static Clock noon() {
		var c = new Clock();
		c.time = 1000;
		c.daySeconds = 1440;
		c.timeOfDay = 0.5f;
		return c;
	}
	static Clock night() {
		Clock c = noon();
		c.timeOfDay = 0.05f;
		return c;
	}

	static Observer at(double x, double z, bool sprinting = false) {
		var o = new Observer();
		o.pos = new DVec3(x, 0, z);
		o.present = true;
		o.sprinting = sprinting;
		return o;
	}

	// Runs the ecosystem; collects hits and notices.
	sealed class Runner {
		public List<HitEvent> hits = new();
		public List<Notice> notices = new();
		public void go(Ecosystem e, Habitat h, Observer o, Clock c, float seconds, float dt = 0.05f) {
			for (float t = 0; t < seconds; t += dt) {
				c.time += dt;
				e.update(dt, h, o, c);
				foreach (var x in e.takeHits()) hits.Add(x);
				foreach (var x in e.takeNotices()) notices.Add(x);
			}
		}
		public HitEvent playerHit() {  // the first blow on the player (call when playerHits() > 0)
			foreach (HitEvent h in hits)
				if (h.victim == kPlayer) return h;
			return hits[0];
		}
		public int playerHits() {
			int n = 0;
			foreach (var h in hits) n += h.victim == kPlayer ? 1 : 0;
			return n;
		}
	}

	static int countOf(Ecosystem e, ushort s) {
		int n = 0;
		foreach (Creature c in e.creatures()) n += c.species == s && c.alive() ? 1 : 0;
		return n;
	}

	static double dist(Creature c, Observer o) => hypot(c.pos.x - o.pos.x, c.pos.z - o.pos.z);

	public static void Run() {
		string err = "";
		g_lib = new SpeciesLibrary();
		if (!g_lib.load("data/life/species.json", ref err)) {
			printf("species: %s\n", err);
			CHECK(false);
			return;
		}
		testLibrary();
		testSpawning();
		testDepletion();
		testRabbit();
		testHerd();
		testBear();
		testWolvesHunt();
		testHostile();
		testElephants();
		testObstacles();
		testRaycastAndCarcass();
		testGiraffeBrowses();
		testAttackStyles();
		testKinds();
		testDifficulty();
		testTaming();
		testTameWolf();
		testNight();
		testHibernation();
		testBirds();
		testLivestock();
	}

	static void testLibrary() {
		CHECK(g_lib.size() == 26);
		SpeciesDef rabbit = g_lib.def(sp("pb:rabbit"));
		CHECK(rabbit.has(kFreeze) && rabbit.has(kZigzag) && !rabbit.has(kHerd));
		CHECK(rabbit.temperament == Temperament.Skittish);
		CHECK(rabbit.density[(int)world.Biome.Grasslands] > 100);
		SpeciesDef wolf = g_lib.def(sp("pb:wolf"));
		CHECK(wolf.has(kPack));
		CHECK(wolf.prey.Contains(sp("pb:deer")));
		CHECK(g_lib.def(sp("pb:deer")).fears.Count == 2);
		CHECK(g_lib.def(sp("pb:giant_scorpion")).has(kBurrow));
		CHECK(!g_lib.def(sp("pb:giant_scorpion")).bleeds);
		CHECK(g_lib.def(sp("pb:bear")).warning.Contains("rears"));
		// Every animal leaves something behind and has a model.
		foreach (SpeciesDef dd in g_lib.defs()) {
			CHECK(dd.drops.Count != 0);
			CHECK(!empty(dd.model));
			CHECK(dd.run >= dd.walk);
		}
		// Bad data is reported.
		var bad = new SpeciesLibrary();
		var d = new SpeciesDef();
		d.id = "x";
		d.preyIds = new List<string> { "nope" };
		bad.add(d);
		string err = "";
		CHECK(!bad.link(ref err) && err.Contains("nope"));
	}

	static void testSpawning() {
		var grass = new Field();
		Ecosystem a = new Ecosystem(g_lib), b = new Ecosystem(g_lib);
		a.setSeed(42);
		b.setSeed(42);
		Runner r1 = new Runner(), r2 = new Runner();
		r1.go(a, grass, at(0, 0), noon(), 1.0f);
		r2.go(b, grass, at(0, 0), noon(), 1.0f);
		// The same world spawns the same animals.
		for (ushort s = 0; s < g_lib.size(); ++s) CHECK(countOf(a, s) == countOf(b, s));
		CHECK(countOf(a, sp("pb:rabbit")) > 3);
		CHECK(countOf(a, sp("pb:elephant")) == 0);  // elephants live on the savannah and in jungles
		// Nothing spawns right next to the player.
		foreach (Creature c in a.creatures()) CHECK(dist(c, at(0, 0)) > 20);

		var savannah = new Field();
		savannah.b = world.Biome.Savannah;
		var sv = new Ecosystem(g_lib);
		sv.setSeed(42);
		var r3 = new Runner();
		r3.go(sv, savannah, at(0, 0), noon(), 1.0f);
		CHECK(countOf(sv, sp("pb:zebra")) > 0);
		CHECK(countOf(sv, sp("pb:deer")) == 0);
		CHECK(countOf(sv, sp("pb:wolf")) == 0);
		// Herds share a group and have one leader.
		foreach (Creature c in sv.creatures())
			if (c.species == sp("pb:zebra")) {
				CHECK(c.group != 0);
				int leaders = 0;
				foreach (Creature o in sv.creatures()) leaders += o.group == c.group && o.leader ? 1 : 0;
				CHECK(leaders == 1);
			}

		// Walking far away puts the animals away; coming back brings them back.
		int before = a.creatures().Count;
		r1.go(a, grass, at(5000, 0), noon(), 1.1f);
		foreach (Creature c in a.creatures()) CHECK(dist(c, at(5000, 0)) < 400);
		r1.go(a, grass, at(0, 0), noon(), 1.1f);
		CHECK(a.creatures().Count == before);
	}

	static void testDepletion() {
		var grass = new Field();
		var e = new Ecosystem(g_lib);
		e.setSeed(7);
		var r = new Runner();
		r.go(e, grass, at(0, 0), noon(), 1.0f);
		ushort rabbit = sp("pb:rabbit");
		int before = countOf(e, rabbit);
		CHECK(before > 2);
		// Kill every rabbit.
		Clock c = noon();
		var ids = new List<uint>();
		foreach (Creature x in e.creatures())
			if (x.species == rabbit) ids.Add(x.id);
		foreach (uint id in ids) {
			Creature x = e.find(id);
			CHECK(e.hit(id, 100, DamageType.Pierce, e.center(x), new DVec3(1, 0, 0), c));
			CHECK(!e.find(id).alive());
		}
		var hits = e.takeHits();
		CHECK(hits.Count == before);
		CHECK(hits.Count == 0 || hits[hits.Count - 1].killed);
		// Leave and come back: the region is still empty of rabbits.
		r.go(e, grass, at(5000, 0), c, 1.1f);
		r.go(e, grass, at(0, 0), c, 1.1f);
		CHECK(countOf(e, rabbit) == 0);
		// Save and load the kills.
		var w = new json.Writer();
		e.write(w);
		var doc = new json.Document();
		string err = "";
		CHECK(doc.parse(w.text(), "life", ref err));
		var e2 = new Ecosystem(g_lib);
		e2.setSeed(7);
		e2.read(doc.root(), ref err);
		CHECK(empty(err));
		r.go(e2, grass, at(0, 0), c, 1.1f);
		CHECK(countOf(e2, rabbit) == 0);
		// A game day later (regrowDays 1) they're back.
		Clock later = c;
		later.time += 1.1 * later.daySeconds;
		r.go(e2, grass, at(5000, 0), later, 1.1f);
		r.go(e2, grass, at(0, 0), later, 1.1f);
		CHECK(countOf(e2, rabbit) == before);
	}

	static Ecosystem quiet() {
		var e = new Ecosystem(g_lib);
		e.autoSpawn = false;
		return e;
	}

	static void testRabbit() {
		var f = new Field();
		Clock c = noon();
		c.timeOfDay = 0.3f;  // morning twilight: rabbits are about
		{
			Ecosystem e = quiet();
			uint id = e.spawn(sp("pb:rabbit"), new DVec3(10, 0, 0));
			var r = new Runner();
			r.go(e, f, at(0, 0), c, 1.0f);
			CHECK(e.find(id).mode == Mode.Freeze);  // you walked near: it holds still
			r.go(e, f, at(6, 0), c, 1.0f);          // closer: it bolts
			CHECK(e.find(id).mode == Mode.Flee);
			r.go(e, f, at(6, 0), c, 3.0f);
			CHECK(dist(e.find(id), at(6, 0)) > 14);
		}
		{
			// Sprinting at it: no freezing, it runs straight away.
			Ecosystem e = quiet();
			uint id = e.spawn(sp("pb:rabbit"), new DVec3(12, 0, 0));
			var r = new Runner();
			r.go(e, f, at(0, 0, true), c, 0.6f);
			CHECK(e.find(id).mode == Mode.Flee);
		}
	}

	static void testHerd() {
		var f = new Field();
		Clock c = noon();
		c.timeOfDay = 0.3f;
		Ecosystem e = quiet();
		uint g = e.newGroup();
		var deer = new List<uint>();
		for (int i = 0; i < 4; ++i) deer.Add(e.spawn(sp("pb:deer"), new DVec3(40.0 + i * 2, 0, (double)i), g, i == 0));
		var r = new Runner();
		r.go(e, f, at(0, 0), c, 1.0f);
		foreach (var id in deer) CHECK(e.find(id).mode != Mode.Flee);  // too far to bother
		// A spear hits one: the whole herd runs.
		Creature first = e.find(deer[2]);
		CHECK(e.hit(deer[2], 10, DamageType.Pierce, e.center(first), new DVec3(1, 0, 0), c));
		r.go(e, f, at(0, 0), c, 0.5f);
		foreach (var id in deer) CHECK(e.find(id).mode == Mode.Flee);
		double before = dist(e.find(deer[0]), at(0, 0));
		r.go(e, f, at(0, 0), c, 2.0f);
		CHECK(dist(e.find(deer[0]), at(0, 0)) > before + 5);
	}

	static void testBear() {
		var f = new Field();
		Ecosystem e = quiet();
		uint id = e.spawn(sp("pb:bear"), new DVec3(0, 0, 11));
		var r = new Runner();
		r.go(e, f, at(0, 0), noon(), 1.0f);
		CHECK(e.find(id).mode == Mode.Warn);
		CHECK(r.notices.Count != 0 && r.notices[0].text.Contains("bear"));
		CHECK(r.playerHits() == 0);
		// Back away slowly and it calms down.
		r.go(e, f, at(0, -12), noon(), 4.0f);
		CHECK(r.playerHits() == 0);
		CHECK(e.find(id).mode != Mode.Charge && e.find(id).mode != Mode.Attack);
		// Walk right up to it: it charges and hits hard.
		var r2 = new Runner();
		Creature b = e.find(id);
		r2.go(e, f, at(b.pos.x, b.pos.z - 3), noon(), 6.0f);
		CHECK(r2.playerHits() > 0);
		if (r2.playerHits() > 0) CHECK(r2.hits[0].damage > 20);
	}

	static void testWolvesHunt() {
		var f = new Field();
		Ecosystem e = quiet();
		uint g = e.newGroup();
		var wolves = new List<uint>();
		for (int i = 0; i < 3; ++i) wolves.Add(e.spawn(sp("pb:wolf"), new DVec3((double)i, 0, 0), g, i == 0));
		foreach (var id in wolves) e.findMut(id).hunger = 1;
		uint deer = e.spawn(sp("pb:deer"), new DVec3(0, 0, 22));
		var r = new Runner();
		r.go(e, f, new Observer(), night(), 40.0f);
		CHECK(!e.find(deer).alive());
		bool eating = false;
		foreach (var id in wolves) eating |= e.find(id).mode == Mode.Eat;
		CHECK(eating);
		CHECK(e.depletion(e.find(deer).home, sp("pb:deer"), night().time + 40, night().daySeconds) == 1);
	}

	static void testHostile() {
		var f = new Field();
		f.b = world.Biome.Desert;
		// A scorpion lies buried by day and bursts out when you step close.
		Ecosystem e = quiet();
		uint id = e.spawn(sp("pb:giant_scorpion"), new DVec3(0, 0, 10));
		e.findMut(id).mode = Mode.Burrowed;
		var r = new Runner();
		r.go(e, f, at(0, 0), noon(), 2.0f);
		CHECK(e.find(id).mode == Mode.Burrowed);
		uint hitId = 0;
		double t = 0;
		CHECK(!e.raycast(new DVec3(0, 0.3, 0), new DVec3(0, 0, 1), 20, true, ref hitId, ref t));  // you can't hit what you can't see
		r.go(e, f, at(0, 8), noon(), 3.0f);
		CHECK(e.find(id).mode != Mode.Burrowed);
		CHECK(r.playerHits() > 0);
		bool venom = false;
		foreach (var h in r.hits) venom |= h.victim == kPlayer && h.venom > 0;
		CHECK(venom);
		// A spider at night comes for you from a distance; by day it waits in ambush.
		Ecosystem s = quiet();
		uint sid = s.spawn(sp("pb:giant_spider"), new DVec3(0, 0, 12));
		var r2 = new Runner();
		r2.go(s, f, at(0, 0), noon(), 2.0f);
		CHECK(s.find(sid).mode == Mode.Ambush);
		r2.go(s, f, at(0, 0), night(), 4.0f);
		CHECK(r2.playerHits() > 0);
	}

	static void testElephants() {
		var f = new Field();
		f.b = world.Biome.Savannah;
		Ecosystem e = quiet();
		uint g = e.newGroup();
		uint mum = e.spawn(sp("pb:elephant"), new DVec3(0, 0, 30), g, true);
		uint calf = e.spawn(sp("pb:elephant"), new DVec3(4, 0, 22), g, false, true);
		CHECK(e.find(calf).young && e.find(calf).scale < e.find(mum).scale);
		var r = new Runner();
		r.go(e, f, at(30, 0), noon(), 2.0f);
		CHECK(r.playerHits() == 0);  // peaceful at a distance
		// Go near the calf: its mother warns, and the calf runs to safety.
		r.go(e, f, at(4, 16), noon(), 2.0f);
		bool warned = false;
		foreach (var n in r.notices) warned |= n.text.Contains("trumpet");
		CHECK(warned);
		CHECK(e.find(calf).mode == Mode.Flee);
		CHECK(r.playerHits() == 0);
		// Ignore the warning and walk up to her: she charges.
		Creature m = e.find(mum);
		r.go(e, f, at(m.pos.x + 3, m.pos.z - 4), noon(), 6.0f);
		CHECK(r.playerHits() > 0);
	}

	static void testObstacles() {
		var f = new Field();
		f.walls.Add((new DVec3(4, 0, -50), new DVec3(5, 3, 50)));  // a long wall at x = 4..5
		f.waterX = 20;
		Ecosystem e = quiet();
		uint id = e.spawn(sp("pb:boar"), new DVec3(0, 0, 0));
		Creature b = e.findMut(id);
		b.mode = Mode.Wander;
		b.goal = new DVec3(30, 0, 0);
		b.hold = 100;
		var r = new Runner();
		for (int i = 0; i < 200; ++i) {
			r.go(e, f, new Observer(), noon(), 0.1f);
			CHECK(e.find(id).pos.x < 4.0);
		}
		// Animals never wade into the sea.
		Ecosystem w = quiet();
		uint z = w.spawn(sp("pb:deer"), new DVec3(15, 0, 0));
		var r2 = new Runner();
		for (int i = 0; i < 100; ++i) {
			r2.go(w, f, at(0, 0, true), noon(), 0.1f);
			CHECK(w.find(z).pos.x <= 20.0);
		}
	}

	static void testRaycastAndCarcass() {
		var f = new Field();
		Ecosystem e = quiet();
		e.carcassSeconds = 5;
		uint id = e.spawn(sp("pb:deer"), new DVec3(0, 0, 5));
		uint got = 0;
		double t = 0;
		CHECK(e.raycast(new DVec3(0, 0.9, 0), new DVec3(0, 0, 1), 10, false, ref got, ref t) && got == id && t > 3 && t < 5);
		CHECK(!e.raycast(new DVec3(0, 0.9, 0), new DVec3(0, 0, -1), 10, false, ref got, ref t));
		e.hit(id, 1000, DamageType.Cut, new DVec3(0, 0.9, 5), new DVec3(0, 0, 1), noon());
		CHECK(!e.raycast(new DVec3(0, 0.2, 0), new DVec3(0, 0, 1), 10, false, ref got, ref t));
		CHECK(e.raycast(new DVec3(0, 0.2, 0), new DVec3(0, 0, 1), 10, true, ref got, ref t) && got == id);
		var r = new Runner();
		r.go(e, f, new Observer(), noon(), 6.0f);
		CHECK(e.find(id) == null);  // the carcass rotted away
	}

	static void testGiraffeBrowses() {
		var f = new Field();
		f.b = world.Biome.Savannah;
		f.trees.Add(new DVec3(12, 0, 0));
		Ecosystem e = quiet();
		uint id = e.spawn(sp("pb:giraffe"), new DVec3(0, 0, 0));
		var r = new Runner();
		bool browsed = false;
		for (int i = 0; i < 120 && !browsed; ++i) {  // it may wander off first
			r.go(e, f, new Observer(), noon(), 0.5f);
			Creature g = e.find(id);
			browsed = g.mode == Mode.Browse && hypot(g.pos.x - 12, g.pos.z) < 2.5;
		}
		CHECK(browsed);
	}

	// Each animal fights its own way: a zebra or horse turns its back and kicks, an elephant charges and tosses you on
	// its tusks, a lion rakes with alternate paws.
	static void testAttackStyles() {
		CHECK(g_lib.def(sp("pb:lion")).attack.style == AttackStyle.Swipe);
		CHECK(g_lib.def(sp("pb:bear")).attack.style == AttackStyle.Swipe);
		CHECK(g_lib.def(sp("pb:zebra")).attack.style == AttackStyle.Kick);
		CHECK(g_lib.def(sp("pb:giraffe")).attack.style == AttackStyle.Kick);
		CHECK(g_lib.def(sp("pb:elephant")).attack.style == AttackStyle.Gore);
		CHECK(g_lib.def(sp("pb:elephant")).has(kCharge) && g_lib.def(sp("pb:elephant")).attack.type == DamageType.Pierce);
		CHECK(g_lib.def(sp("pb:boar")).attack.style == AttackStyle.Gore);
		CHECK(g_lib.def(sp("pb:wolf")).attack.style == AttackStyle.Bite);
		CHECK(g_lib.def(sp("pb:giant_scorpion")).attack.style == AttackStyle.Sting);
		AttackStyle st = default;
		CHECK(attackStyleFromId("gore", ref st) && st == AttackStyle.Gore && !attackStyleFromId("headbutt", ref st));
		CHECK(attackStyleId(AttackStyle.Kick) == "kick");
		// The horse: a herd grazer that kicks, can be tamed, and is hunted.
		SpeciesDef horse = g_lib.def(sp("pb:horse"));
		CHECK(!horse.enemy() && horse.has(kHerd) && horse.has(kKick) && horse.attack.style == AttackStyle.Kick);
		CHECK(horse.tameable() && horse.eats("pb:wild_grain"));
		CHECK(horse.density[(int)world.Biome.Grasslands] > 0);
		foreach (string hunter in new[] { "pb:wolf", "pb:lion" }) {
			var prey = g_lib.def(sp(hunter)).prey;
			CHECK(prey.Contains(sp("pb:horse")));
		}

		var f = new Field();
		f.b = world.Biome.Savannah;
		float rearOff(Creature c, DVec3 p) {  // how far its hindquarters are from pointing at p
			float a = (float)Math.Atan2(p.x - c.pos.x, p.z - c.pos.z) + 3.14159265f - c.yaw;
			while (a > 3.14159265f) a -= 2 * 3.14159265f;
			while (a < -3.14159265f) a += 2 * 3.14159265f;
			return Math.Abs(a);
		}
		// Slap a zebra (or a horse) that's facing you: it spins round and kicks you away.
		foreach (string kicker in new[] { "pb:zebra", "pb:horse" }) {
			Ecosystem e = quiet();
			uint id = e.spawn(sp(kicker), new DVec3(0, 0, 1.9));
			Creature z = e.findMut(id);
			z.yaw = 3.14159265f;  // looking at you
			z.scale = 1;
			e.hit(id, 1, DamageType.Blunt, new DVec3(0, 1, 1.9), new DVec3(0, 0, 1), noon());
			var r = new Runner();
			Observer me = at(0, 0);
			float offAtWindup = -1;
			for (int i = 0; i < 80 && r.playerHits() == 0; ++i) {
				Creature cc = e.find(id);
				if (cc.windup >= 0 && offAtWindup < 0) offAtWindup = rearOff(cc, me.pos);
				r.go(e, f, me, noon(), 0.05f);
			}
			CHECK(offAtWindup >= 0 && offAtWindup < 0.75f);  // its back was to you when it started the kick
			CHECK(r.playerHits() == 1);
			if (r.playerHits() == 1) {
				HitEvent h = r.playerHit();
				CHECK(h.type == DamageType.Blunt);
				CHECK(h.knock.z < -2 && h.knock.y > 1);  // back (away from it) and up
			}
			Creature c = e.find(id);
			CHECK(c.strikes == 1 && c.struck < 0.2f && c.windup < 0);
		}
		// Step back as it turns, and the kick misses.
		{
			Ecosystem e = quiet();
			uint id = e.spawn(sp("pb:zebra"), new DVec3(0, 0, 1.9));
			e.findMut(id).yaw = 3.14159265f;
			e.findMut(id).scale = 1;
			e.hit(id, 1, DamageType.Blunt, new DVec3(0, 1, 1.9), new DVec3(0, 0, 1), noon());
			var r = new Runner();
			r.go(e, f, at(0, 0), noon(), 0.4f);
			CHECK(e.find(id).mode == Mode.Attack || e.find(id).mode == Mode.Chase);
			r.go(e, f, at(0, -2.5, true), noon(), 2.0f);
			CHECK(r.playerHits() == 0);
		}
		// Annoy an elephant from across the clearing: she charges, dips her tusks and throws you.
		{
			Ecosystem e = quiet();
			uint id = e.spawn(sp("pb:elephant"), new DVec3(0, 0, 14));
			e.findMut(id).yaw = 3.14159265f;
			e.hit(id, 5, DamageType.Pierce, new DVec3(0, 1.5, 14), new DVec3(0, 0, 1), noon());
			var r = new Runner();
			bool charged = false;
			for (int i = 0; i < 200 && r.playerHits() == 0; ++i) {
				r.go(e, f, at(0, 0), noon(), 0.05f);
				charged |= e.find(id).mode == Mode.Charge;
			}
			CHECK(charged);
			CHECK(r.playerHits() == 1);
			if (r.playerHits() == 1) {
				HitEvent h = r.playerHit();
				CHECK(h.type == DamageType.Pierce && h.damage > 30);
				CHECK(h.knock.z < -4 && h.knock.y > 5);  // tossed: away from her and high
			}
		}
		// A lion swipes with one paw, then the other.
		{
			Ecosystem e = quiet();
			uint id = e.spawn(sp("pb:lion"), new DVec3(0, 0, 2.2));
			e.findMut(id).yaw = 3.14159265f;
			e.findMut(id).target = kPlayer;
			e.findMut(id).anger = 30;
			e.findMut(id).angerAt = kPlayer;
			var r = new Runner();
			r.go(e, f, at(0, 0), night(), 4.0f);
			CHECK(r.playerHits() >= 2);
			CHECK(e.find(id).strikes >= 2);
			foreach (HitEvent h in r.hits)
				if (h.victim == kPlayer) CHECK(h.type == DamageType.Claw && h.knock.z < 0 && h.knock.y < 1);
		}
	}

	static void testKinds() {
		foreach (string id in new[] { "pb:wolf", "pb:bear", "pb:lion", "pb:giant_scorpion", "pb:giant_spider" }) CHECK(g_lib.def(sp(id)).enemy());
		foreach (string id in new[] { "pb:rabbit", "pb:fox", "pb:deer", "pb:boar", "pb:zebra", "pb:giraffe", "pb:elephant" })
			CHECK(!g_lib.def(sp(id)).enemy());
		foreach (string id in new[] { "pb:rabbit", "pb:fox", "pb:deer", "pb:boar", "pb:wolf", "pb:elephant" }) CHECK(g_lib.def(sp(id)).tameable());
		foreach (string id in new[] { "pb:bear", "pb:lion", "pb:giant_spider", "pb:giant_scorpion", "pb:zebra", "pb:giraffe" })
			CHECK(!g_lib.def(sp(id)).tameable());
		CHECK(g_lib.def(sp("pb:wolf")).eats("pb:raw_meat") && !g_lib.def(sp("pb:wolf")).eats("pb:berries"));
		CHECK(g_lib.def(sp("pb:wolf")).fighter() && !g_lib.def(sp("pb:rabbit")).fighter() && !g_lib.def(sp("pb:fox")).fighter());
		foreach (SpeciesDef d in g_lib.defs()) CHECK(d.tameMin <= d.tameMax);
		// The default follows the temperament; the file can say otherwise; nonsense is refused.
		CHECK(defaultKind(Temperament.Hostile) == Kind.Enemy && defaultKind(Temperament.Defensive) == Kind.Neutral);
		Kind k = default;
		CHECK(kindFromId("enemy", ref k) && k == Kind.Enemy && !kindFromId("friend", ref k));
		CHECK(kindName(Kind.Neutral) == "Neutral");
	}

	// Demanding: more enemies, tougher animals.
	static void testDifficulty() {
		var forest = new Field();
		forest.b = world.Biome.Taiga;
		void census(float enemies, float health, out int enemyCount, out int neutralCount, out float wolfHealth) {
			var e = new Ecosystem(g_lib);
			e.setSeed(5);
			e.maxCreatures = 5000;
			e.spawnRadius = 1500;
			e.despawnRadius = 1700;
			e.enemySpawnScale = enemies;
			e.healthScale = health;
			var r = new Runner();
			r.go(e, forest, at(0, 0), noon(), 0.1f);
			enemyCount = neutralCount = 0;
			wolfHealth = 0;
			foreach (Creature c in e.creatures()) {
				if (g_lib.def(c.species).enemy()) enemyCount += 1;
				else neutralCount += 1;
				if (c.species == sp("pb:wolf") && !c.young) wolfHealth = max(wolfHealth, c.maxHealth);
			}
		}
		census(1, 1, out int en, out int nn, out float wn);
		census(2, 1.5f, out int ed, out int nd, out float wd);
		printf("  enemies: normal %d, demanding %d; neutrals %d / %d; wolf health %.0f / %.0f\n", en, ed, nn, nd, (double)wn, (double)wd);
		CHECK(en > 5);
		CHECK(ed > en * 1.6 && ed < en * 2.4);
		CHECK(nd == nn);
		CHECK(Math.Abs(wd - wn * 1.5f) < 0.01f);
	}

	static void testTaming() {
		var f = new Field();
		Clock c = noon();
		c.timeOfDay = 0.3f;  // rabbits are about
		ushort rabbit = sp("pb:rabbit");
		Ecosystem e = quiet();
		uint id = e.spawn(rabbit, new DVec3(9, 0, 0));
		ulong home = e.find(id).home;
		Observer me = at(0, 0);
		me.held = "pb:berries";
		var r = new Runner();
		// Holding berries and walking: it comes to you instead of freezing.
		r.go(e, f, me, c, 4.0f);
		CHECK(e.find(id).lured);
		CHECK(dist(e.find(id), me) < 3);
		// The wrong food: it doesn't eat that, and nothing is used up.
		CHECK(e.feed(id, "pb:raw_meat", me, c).what == Feed.WrongFood);
		// Feed it until it's yours (1 or 2 feeds).
		FeedResult fr;
		int feeds = 0;
		do {
			fr = e.feed(id, "pb:berries", me, c);
			++feeds;
		} while (fr.what == Feed.Fed && feeds < 10);
		CHECK(fr.what == Feed.Tamed);
		CHECK(feeds >= 1 && feeds <= 2);
		Creature t = e.find(id);
		CHECK(t.tame && !empty(t.name) && t.group == 0);
		CHECK(e.tameCount() == 1);
		CHECK(e.depletion(home, rabbit, c.time, c.daySeconds) == 1);  // its home gets another, in time
		// It follows you.
		Observer away = me;
		away.pos = new DVec3(25, 0, 0);
		r.go(e, f, away, c, 8.0f);
		CHECK(dist(e.find(id), away) < 5);
		// Too far: it catches up at once.
		away.pos = new DVec3(300, 0, 0);
		r.go(e, f, away, c, 1.0f);
		CHECK(dist(e.find(id), away) < 6);
		// Told to stay, it stays.
		e.setStay(id, true);
		DVec3 spot = e.find(id).pos;
		away.pos = new DVec3(340, 0, 0);
		r.go(e, f, away, c, 6.0f);
		CHECK(hypot(e.find(id).pos.x - spot.x, e.find(id).pos.z - spot.z) < 5);
		// Fed when not hurt: not hungry. Hurt: it heals.
		CHECK(e.feed(id, "pb:berries", away, c).what == Feed.Full);
		e.findMut(id).health = 1;
		CHECK(e.feed(id, "pb:berries", away, c).what == Feed.Healed && e.find(id).health > 1);
		// Called, it comes.
		CHECK(e.callTame(away.pos, 80) == 1);
		CHECK(!e.find(id).stay);
		r.go(e, f, away, c, 10.0f);
		CHECK(dist(e.find(id), away) < 5);
		e.rename(id, "  Flopsy  ");
		CHECK(e.find(id).name == "Flopsy");

		// Saved with the world; nothing else alive is.
		e.setStay(id, true);
		e.spawn(rabbit, new DVec3(50, 0, 50));
		var w = new json.Writer();
		e.write(w);
		var doc = new json.Document();
		string err = "";
		CHECK(doc.parse(w.text(), "life", ref err));
		Ecosystem e2 = quiet();
		e2.read(doc.root(), ref err);
		CHECK(empty(err));
		CHECK(e2.creatures().Count == 1);
		if (e2.creatures().Count != 0) {
			Creature back = e2.creatures()[0];
			CHECK(back.tame && back.stay && back.name == "Flopsy" && back.species == rabbit);
			CHECK(hypot(back.pos.x - e.find(id).pos.x, back.pos.z - e.find(id).pos.z) < 0.01);
		}

		// Tame animals are never put away with their region.
		var roam = new Ecosystem(g_lib);
		roam.setSeed(3);
		uint pet = roam.spawn(rabbit, new DVec3(0, 0, 0));
		roam.findMut(pet).tame = true;
		roam.findMut(pet).stay = true;
		roam.findMut(pet).stayAt = new DVec3(0, 0, 0);
		var rr = new Runner();
		rr.go(roam, f, at(0, 0), c, 1.1f);
		rr.go(roam, f, at(5000, 0), c, 1.1f);
		CHECK(roam.find(pet) != null);

		// Set free, it's wild again.
		e.release(id);
		CHECK(!e.find(id).tame && empty(e.find(id).name));
		CHECK(e.tameCount() == 0);

		// A rabbit you've just hit won't eat from your hand.
		Ecosystem h = quiet();
		uint hurt = h.spawn(rabbit, new DVec3(2, 0, 0));
		CHECK(h.hit(hurt, 1, DamageType.Blunt, h.center(h.find(hurt)), new DVec3(1, 0, 0), c));
		CHECK(h.feed(hurt, "pb:berries", me, c).what == Feed.Angry);
		// Animals with no "tame" entry can't be tamed.
		uint bear = h.spawn(sp("pb:bear"), new DVec3(0, 0, 30));
		CHECK(h.feed(bear, "pb:raw_meat", me, c).what == Feed.CantTame);
	}

	static void testTameWolf() {
		var f = new Field();
		ushort wolf = sp("pb:wolf");
		Ecosystem e = quiet();
		uint id = e.spawn(wolf, new DVec3(6, 0, 0));
		Observer me = at(0, 0);
		me.held = "pb:raw_meat";
		// An enemy only comes for food if you crouch.
		CHECK(!e.lured(e.find(id), me));
		me.sneaking = true;
		CHECK(e.lured(e.find(id), me));
		me.sprinting = true;
		CHECK(!e.lured(e.find(id), me));
		me.sprinting = false;
		Clock c = noon();
		var fr = new FeedResult();
		for (int i = 0; i < 10 && fr.what != Feed.Tamed; ++i) fr = e.feed(id, "pb:raw_meat", me, c);
		CHECK(fr.what == Feed.Tamed);
		CHECK(fr.needed >= 3 && fr.needed <= 5);

		// A spider comes for you at night: your wolf goes for it.
		uint spider = e.spawn(sp("pb:giant_spider"), new DVec3(0, 0, 14));
		var r = new Runner();
		r.go(e, f, at(0, 0), night(), 12.0f);
		int bites = 0;
		foreach (var h in r.hits) bites += h.attacker == id && h.victim == spider ? 1 : 0;
		CHECK(bites > 0);
		// It never turns on you.
		foreach (var h in r.hits) CHECK(!(h.attacker == id && h.victim == kPlayer));

		// You strike a deer: your wolf joins in.
		Ecosystem d = quiet();
		uint w2 = d.spawn(wolf, new DVec3(0, 0, 2));
		d.findMut(w2).tame = true;
		uint deer = d.spawn(sp("pb:deer"), new DVec3(0, 0, 6));
		CHECK(d.hit(deer, 1, DamageType.Pierce, d.center(d.find(deer)), new DVec3(0, 0, 1), noon()));
		CHECK(d.find(w2).target == deer);
		CHECK(d.find(w2).mode == Mode.Chase);
	}

	// After dark, more of the night's enemies come up; by day the extras slip away. Schedules follow the sun.
	static void testNight() {
		{
			Clock c = noon();
			CHECK(c.daylight());
			c.sunHeight = -0.3f;  // a winter afternoon after sunset
			CHECK(!c.daylight());
			c = night();
			CHECK(!c.daylight());
			c.timeOfDay = 0.27f;  // just after sunrise on an even day
			CHECK(c.daylight());
			Clock a = noon(), b = noon();
			a.time = 1440 * 3.8;  // an evening...
			b.time = 1440 * 4.2;  // ...and the next morning: one night
			CHECK(a.night() == b.night());
		}
		var jungle = new Field();
		jungle.b = world.Biome.Jungle;
		ushort spider = sp("pb:giant_spider");
		var e = new Ecosystem(g_lib);
		e.setSeed(9);
		e.maxCreatures = 5000;
		e.spawnRadius = 1200;
		e.despawnRadius = 1400;
		var r = new Runner();
		r.go(e, jungle, at(0, 0), noon(), 0.1f);
		int byDay = countOf(e, spider);
		int neutralDay = 0;
		foreach (Creature c in e.creatures()) neutralDay += !g_lib.def(c.species).enemy() ? 1 : 0;
		// Night falls: the regions about you fill with prowlers.
		Clock dark = night();
		r.go(e, jungle, at(0, 0), dark, 1.1f);
		int byNight = countOf(e, spider);
		int prowlers = 0, neutralNight = 0;
		foreach (Creature c in e.creatures()) {
			prowlers += c.prowler ? 1 : 0;
			neutralNight += !g_lib.def(c.species).enemy() ? 1 : 0;
			if (c.prowler) CHECK(c.species == spider && !c.young);
		}
		printf("  spiders: %d by day, %d by night (%d prowlers)\n", byDay, byNight, prowlers);
		CHECK(byDay > 10);
		CHECK(byNight > byDay * 1.5 && byNight < byDay * 2.6);
		CHECK(neutralNight == neutralDay);
		// Still the same night a minute later: no more come.
		r.go(e, jungle, at(0, 0), dark, 1.1f);
		CHECK(countOf(e, spider) == byNight);
		// A prowler killed isn't one of the region's own: the region isn't short a spider tomorrow.
		foreach (Creature c in e.creatures())
			if (c.prowler) {
				ulong home = c.home;
				CHECK(e.hit(c.id, 1e6f, DamageType.Cut, c.pos, new DVec3(1, 0, 0), dark));
				CHECK(e.depletion(home, spider, dark.time, dark.daySeconds) == 0);
				break;
			}
		// Day breaks: the prowlers slip away, those far from you at once.
		Clock dawn = noon();
		dawn.time = dark.time + 600;
		r.go(e, jungle, at(0, 0), dawn, 1.1f);
		int left = 0;
		foreach (Creature c in e.creatures())
			if (c.prowler && c.alive()) {
				++left;
				CHECK(dist(c, at(0, 0)) <= 40 || c.mode == Mode.Chase || c.mode == Mode.Attack);
			}
		CHECK(countOf(e, spider) <= byDay + left);
		// No night bonus: as many by night as by day.
		var plain = new Ecosystem(g_lib);
		plain.setSeed(9);
		plain.maxCreatures = 5000;
		plain.spawnRadius = 1200;
		plain.despawnRadius = 1400;
		plain.nightEnemies = 0;
		var r2 = new Runner();
		r2.go(plain, jungle, at(0, 0), dark, 0.1f);
		CHECK(countOf(plain, spider) == byDay);
	}

	// Bears sleep through the winter: a sleeping bear stays asleep when you walk past at a distance it would hear in
	// summer.
	static void testHibernation() {
		var f = new Field();
		f.b = world.Biome.Taiga;
		CHECK(g_lib.def(sp("pb:bear")).has(kHibernate));
		CHECK(!g_lib.def(sp("pb:wolf")).has(kHibernate));
		Clock winter = noon(), summer = noon();
		winter.season = 3;
		summer.season = 1;
		CHECK(winter.winter() && !summer.winter());
		// Far from anyone, at noon: up and about in summer, asleep in winter.
		{
			Ecosystem ea = quiet();
			uint a = ea.spawn(sp("pb:bear"), new DVec3(0, 0, 0));
			var ra = new Runner();
			ra.go(ea, f, at(300, 300), summer, 3.0f);
			CHECK(ea.find(a).mode != Mode.Sleep);
		}
		Ecosystem e = quiet();
		uint b = e.spawn(sp("pb:bear"), new DVec3(0, 0, 0));
		var r = new Runner();
		r.go(e, f, at(300, 300), winter, 3.0f);
		CHECK(e.find(b).mode == Mode.Sleep);
		// Walk by at 14 m: it sleeps on.
		r.go(e, f, at(0, -14), winter, 3.0f);
		CHECK(e.find(b).mode == Mode.Sleep);
		CHECK(r.playerHits() == 0);
		// Other animals keep their days.
		Ecosystem e2 = quiet();
		uint w = e2.spawn(sp("pb:deer"), new DVec3(0, 0, 0));
		var r2 = new Runner();
		r2.go(e2, f, at(300, 300), winter, 3.0f);
		CHECK(e2.find(w).mode != Mode.Sleep);
	}

	// Birds (0.21): flight, roosting, swimming, the seagull's theft, a swan guarding a nest, the flock in the air, a
	// rooster at dawn, geese gone in winter, a tame hen's eggs.
	static void testBirds() {
		SpeciesDef duck = g_lib.def(sp("pb:duck"));
		CHECK(duck.flies() && duck.has(kSwim) && duck.has(kDabble) && duck.lays == "pb:egg" && duck.tameable());
		SpeciesDef gull = g_lib.def(sp("pb:seagull"));
		CHECK(gull.has(kSteal) && gull.has(kSwim) && !gull.tameable());
		SpeciesDef swan = g_lib.def(sp("pb:swan"));
		CHECK(swan.has(kHiss) && swan.has(kGuardNest) && swan.attack.style == AttackStyle.Buffet && swan.attack.knock > 0);
		CHECK(g_lib.def(sp("pb:goose")).has(kMigrate) && g_lib.def(sp("pb:goose")).has(kHonk));
		CHECK(g_lib.def(sp("pb:wild_chicken")).has(kCrow) && g_lib.def(sp("pb:wild_chicken")).has(kPerch));
		CHECK(g_lib.def(sp("pb:wild_turkey")).has(kFan) && g_lib.def(sp("pb:peacock")).has(kFan));
		CHECK(g_lib.def(sp("pb:fox")).prey.Count == 4);
		CHECK(modeName(Mode.Fly) == "fly" && modeName(Mode.Perch) == "perch" && modeName(Mode.Dead) == "dead");

		// Run at a pigeon and it bursts into the air; with you gone it comes down again, well off.
		{
			var f = new Field();
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint id = e.spawn(sp("pb:pigeon"), new DVec3(0, 0, 0));
			var r = new Runner();
			r.go(e, f, at(-5, 0, true), noon(), 2);
			Creature c = e.find(id);
			CHECK(c.mode == Mode.Flee);
			CHECK(c.flying);
			CHECK(c.pos.y > 1.0);
			CHECK(c.flap != 0);
			// (It may well take off again on its own once it's down: look for the landing, not the moment.)
			bool landed = false;
			DVec3 where = new DVec3();
			for (int i = 0; i < 80 && !landed; ++i) {
				r.go(e, f, at(-400, 0), noon(), 0.5f);
				landed = !c.flying && c.pos.y == 0 && c.mode != Mode.Flee;
				where = c.pos;
			}
			CHECK(landed);
			CHECK(hypot(where.x, where.z) > 15);
			// Shot out of the air, a bird falls to the ground.
			r.go(e, f, at(c.pos.x - 5, c.pos.z, true), noon(), 1.5f);
			CHECK(c.flying && c.pos.y > 0.5);
			CHECK(e.hit(id, 100, DamageType.Pierce, c.pos, new DVec3(1, 0, 0), noon()));
			CHECK(!c.alive());
			r.go(e, f, at(-400, 0), noon(), 4);
			CHECK(!c.flying);
			CHECK(c.pos.y == 0);
		}
		// At night a pigeon flies up to roost in a tree, and comes down for the day.
		{
			var f = new Field();
			f.trees.Add(new DVec3(8, 0, 8));
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint id = e.spawn(sp("pb:pigeon"), new DVec3(0, 0, 0));
			var r = new Runner();
			r.go(e, f, at(-400, 0), night(), 25);
			Creature c = e.find(id);
			CHECK(c.perched);
			CHECK(c.mode == Mode.Perch);
			CHECK(Math.Abs(c.pos.y - 4) < 0.01);
			CHECK(hypot(c.pos.x - 8, c.pos.z - 8) < 0.5);
			bool down = false;
			for (int i = 0; i < 140 && !down; ++i) {
				r.go(e, f, at(-400, 0), noon(), 0.5f);
				down = !c.perched && !c.flying && c.pos.y == 0;
			}
			CHECK(down);
		}
		// Ducks float; a fox can't follow them onto the water.
		{
			var f = new Field();
			f.waterX = 5;
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint d = e.spawn(sp("pb:duck"), new DVec3(12, 0, 0));
			uint x = e.spawn(sp("pb:fox"), new DVec3(-2, 0, 0));
			Creature fox = e.findMut(x);
			fox.hunger = 1;
			var r = new Runner();
			r.go(e, f, at(-400, 0), night(), 1);
			CHECK(e.find(d).swimming);
			r.go(e, f, at(-400, 0), night(), 12);
			CHECK(e.find(x).pos.x < 5.5);
			CHECK(e.find(d).alive());
		}
		// A seagull snatches the food out of your hand, then makes off with it; nothing in your hand, nothing taken.
		{
			var f = new Field();
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint id = e.spawn(sp("pb:seagull"), new DVec3(0, 0, 0));
			Observer o = at(16, 0);  // in sight, but not so close that a wary bird moves off
			o.held = "pb:bread";
			Clock c = noon();
			var thefts = new List<uint>();
			for (float t = 0; t < 1.5f && thefts.Count == 0; t += 0.05f) {
				c.time += 0.05;
				e.update(0.05f, f, o, c);
				foreach (uint th in e.takeThefts()) thefts.Add(th);
			}
			CHECK(thefts.Count == 0);  // not food, as far as the gull knows
			o.heldFood = true;  // a gull off on a flight of its own comes about for this as soon as it sees it
			for (float t = 0; t < 90 && thefts.Count == 0; t += 0.05f) {
				c.time += 0.05;
				e.update(0.05f, f, o, c);
				foreach (uint th in e.takeThefts()) thefts.Add(th);
			}
			CHECK(thefts.Count == 1 && thefts[0] == id);
			Creature g = e.find(id);
			CHECK(g.flying && g.mode == Mode.Flee && g.cooldown > 20);
			var r = new Runner();
			r.go(e, f, o, c, 3);
			CHECK(e.takeThefts().Count == 0);  // not again for a while
			CHECK(dist(g, o) > 6);
		}
		// Rob a nest and the swan beside it hisses and comes at you, beating with its wings.
		{
			var f = new Field();
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint id = e.spawn(sp("pb:swan"), new DVec3(0, 0, 0));
			var r = new Runner();
			r.go(e, f, at(7, 0), noon(), 1);
			CHECK(e.find(id).mode != Mode.Chase && e.find(id).mode != Mode.Attack);
			e.disturb(new DVec3(3, 0, 0), 16);
			r.go(e, f, at(7, 0), noon(), 1);
			Creature sw = e.find(id);
			CHECK(sw.target == kPlayer);
			CHECK(sw.mode == Mode.Chase || sw.mode == Mode.Attack);
			bool hissed = false;
			foreach (Notice n in r.notices) hissed = hissed || n.text.Contains("hisses");
			CHECK(hissed);
			r.go(e, f, at(7, 0), noon(), 12);
			CHECK(r.playerHits() > 0);
			CHECK(r.playerHit().knock.x != 0 && r.playerHit().type == DamageType.Blunt);
		}
		// The flock takes to the air together.
		{
			var f = new Field();
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint grp = e.newGroup();
			var ids = new List<uint>();
			for (int i = 0; i < 4; ++i) ids.Add(e.spawn(sp("pb:duck"), new DVec3(i * 1.5, 0, 0), grp, i == 0));
			var r = new Runner();
			r.go(e, f, at(-6, 0, true), noon(), 2.5f);
			int flying = 0;
			foreach (uint id in ids) flying += e.find(id).flying ? 1 : 0;
			CHECK(flying == 4);
		}
		// The rooster crows at dawn, once.
		{
			var f = new Field();
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint grp = e.newGroup();
			e.spawn(sp("pb:wild_chicken"), new DVec3(0, 0, 0), grp, true);
			e.spawn(sp("pb:wild_chicken"), new DVec3(1, 0, 1), grp, false);
			Clock dawn = noon();
			dawn.timeOfDay = 0.27f;
			var r = new Runner();
			r.go(e, f, at(14, 0), dawn, 6);  // out of the hen's flight distance, or her alarm sends him into the air first
			int crows = 0;
			foreach (Notice n in r.notices) crows += n.text.Contains("crows") ? 1 : 0;
			CHECK(crows == 1);
		}
		// Geese fly south: none in winter, back in summer.
		{
			var lib = new SpeciesLibrary();
			lib.add(g_lib.def(sp("pb:goose")));
			string err = "";
			CHECK(lib.link(ref err));
			var f = new Field();
			f.b = world.Biome.Swamp;
			var e = new Ecosystem(lib);
			e.setSeed(11);
			e.spawnRadius = 320;
			e.despawnRadius = 400;
			Clock winter = noon();
			winter.season = 3;
			var r = new Runner();
			r.go(e, f, at(0, 0), winter, 1.1f);
			CHECK(countOf(e, 0) == 0);
			var e2 = new Ecosystem(lib);
			e2.setSeed(11);
			e2.spawnRadius = 320;
			e2.despawnRadius = 400;
			Clock summer = noon();
			summer.season = 1;
			r.go(e2, f, at(0, 0), summer, 1.1f);
			CHECK(countOf(e2, 0) > 0);
		}
		// A tame hen lays an egg a day; the eggs are saved with her.
		{
			var f = new Field();
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint id = e.spawn(sp("pb:wild_chicken"), new DVec3(0, 0, 0));
			e.makeTame(id, 1000);
			var r = new Runner();
			r.go(e, f, at(2, 0), noon(), 1500, 0.1f);
			Creature hen = e.find(id);
			CHECK(hen.eggs == 1);
			bool laid = false;
			foreach (Notice n in r.notices) laid = laid || n.text.Contains("laid an egg");
			CHECK(laid);
			var w = new json.Writer();
			e.write(w);
			var doc = new json.Document();
			string err = "";
			CHECK(doc.parse(w.text(), "life", ref err));
			var e2 = new Ecosystem(g_lib);
			e2.read(doc.root(), ref err);
			CHECK(empty(err));
			CHECK(e2.creatures().Count == 1 && e2.creatures()[0].eggs == 1 && e2.creatures()[0].tame);
			CHECK(e2.takeEggs(e2.creatures()[0].id) == 1);
			CHECK(e2.takeEggs(e2.creatures()[0].id) == 0);
			CHECK(e.takeEggs(id) == 1);
		}
	}

	static void testLivestock() {
		SpeciesDef cow = g_lib.def(sp("pb:cow"));
		CHECK(cow.tameable() && cow.milk.item == "pb:milk" && cow.milk.count == 4 && empty(cow.wool.item));
		CHECK(cow.attack.style == AttackStyle.Gore && cow.has(kCharge) && cow.has(kGuardYoung) && cow.growDays > 0);
		SpeciesDef sheep = g_lib.def(sp("pb:sheep"));
		CHECK(sheep.wool.item == "pb:wool" && sheep.wool.count == 3 && sheep.wool.days == 6 && sheep.milk.item == "pb:milk");
		SpeciesDef llama = g_lib.def(sp("pb:llama"));
		CHECK(llama.wool.item == "pb:wool" && empty(llama.milk.item) && llama.has(kSentinel));
		CHECK(g_lib.def(sp("pb:goat")).milk.count == 2 && g_lib.def(sp("pb:pig")).has(kRoot));
		CHECK(g_lib.def(sp("pb:elephant")).has(kMatriarch) && !cow.has(kMatriarch));
		CHECK(traitId(kMatriarch) == "matriarch");

		// Sexes: a herd has both; its leader is a bull, but an elephant herd follows a matriarch.
		{
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			e.setSeed(3);
			int females = 0, males = 0;
			uint g = e.newGroup();
			uint bull = e.spawn(sp("pb:cow"), new DVec3(0, 0, 0), g, true);
			for (int i = 0; i < 40; ++i) {
				Creature c = e.find(e.spawn(sp("pb:cow"), new DVec3((double)i, 0, 0), g));
				if (c.female) females++;
				else males++;
			}
			CHECK(females >= 8 && males >= 8);
			CHECK(!e.find(bull).female);
			uint matriarch = e.spawn(sp("pb:elephant"), new DVec3(100, 0, 0), e.newGroup(), true);
			CHECK(e.find(matriarch).female);
		}
		// A calf grows up: smaller and weaker at first, full size and health in `growDays`.
		{
			var f = new Field();
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			uint id = e.spawn(sp("pb:cow"), new DVec3(0, 0, 0), 0, false, true);
			Creature c = e.find(id);
			CHECK(c.young && c.grow < 1 && c.scale < c.adultScale && c.maxHealth < cow.health);
			float scale0 = c.scale;
			Clock k = noon();
			var r = new Runner();
			r.go(e, f, at(200, 0), k, 2);
			c = e.find(id);
			CHECK(c.scale > scale0);
			// Jump the clock most of the way: growth is by world time, not by ticks.
			k.time += (double)cow.growDays * k.daySeconds;
			r.go(e, f, at(200, 0), k, 1);
			c = e.find(id);
			CHECK(!c.young && c.grow >= 1 && Math.Abs(c.scale - c.adultScale) < 1e-4f && c.maxHealth == cow.health);
		}
		// Milk and wool: once a period, from a tame adult female (milk) or a tame adult (wool); saved and loaded.
		{
			var e = new Ecosystem(g_lib);
			e.autoSpawn = false;
			e.setSeed(5);
			uint id = e.spawn(sp("pb:sheep"), new DVec3(0, 0, 0));
			Clock k = noon();
			CHECK(e.milk(id, k) == 0 && e.shear(id, k) == 0);  // wild
			e.makeTame(id, k.time);
			Creature c = e.findMut(id);
			c.female = true;
			c.young = false;
			CHECK(e.milk(id, k) == 1);
			CHECK(e.milk(id, k) == 0);
			CHECK(e.shear(id, k) == 3);
			CHECK(e.find(id).shorn);
			CHECK(e.shear(id, k) == 0);
			c.female = false;
			k.time += 2 * k.daySeconds;
			CHECK(e.milk(id, k) == 0);  // a ram
			c.female = true;
			CHECK(e.milk(id, k) == 1);
			CHECK(e.shear(id, k) == 0);  // the fleece takes six days
			var w = new json.Writer();
			e.write(w);
			var doc = new json.Document();
			string err = "";
			CHECK(doc.parse(w.text(), "life", ref err));
			var e2 = new Ecosystem(g_lib);
			e2.autoSpawn = false;
			e2.read(doc.root(), ref err);
			CHECK(empty(err));
			Creature c2 = e2.find(id);
			CHECK(c2 != null && c2.female && c2.milked == e.find(id).milked && c2.shornAt == e.find(id).shornAt);
			var f = new Field();
			var r = new Runner();
			r.go(e2, f, at(100, 0), k, 0.3f);
			CHECK(e2.find(id).shorn);
			k.time += 5 * k.daySeconds;
			r.go(e2, f, at(100, 0), k, 0.3f);
			CHECK(!e2.find(id).shorn);
			CHECK(e2.shear(id, k) == 3);
		}
	}
}
