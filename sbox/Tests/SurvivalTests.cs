// tests/survival_tests.cpp: survival rules and world state (src/survival): a play-through from bare hands to bronze,
// plus needs and saves. Run from the repository root.
using System.IO;
using PolyBrick;
using static PolyBrick.survival;
using CellPos = PolyBrick.world.CellPos;

static partial class SurvivalTests {
	static PartLibrary g_parts = new PartLibrary();
	static world.FeatureLibrary g_features = new world.FeatureLibrary();
	static Rules g_rules = new Rules();
	static life.SpeciesLibrary g_species = new life.SpeciesLibrary();

	static void printf(string fmt, params object[] a) => Console.Write(sprintf(fmt, a));

	static ItemIndex item(string id) {
		ItemIndex i = g_rules.findItem(id);
		if (i == kNoItem) printf("missing item %s\n", id);
		return i;
	}
	static ProcessIndex proc(string id) => g_rules.findProcess(id);

	// std::filesystem::remove_all, and a file's bytes ("" if it isn't there).
	static void removeAll(string p) {
		if (Directory.Exists(p)) Directory.Delete(p, true);
		else if (File.Exists(p)) File.Delete(p);
	}
	static byte[] slurp(string p) => File.Exists(p) ? File.ReadAllBytes(p) : new byte[0];
	static bool sameBytes(byte[] a, byte[] b) => a.AsSpan().SequenceEqual(b);
	// std::map ==
	static bool sameMap<K, V>(SortedDictionary<K, V> a, SortedDictionary<K, V> b) {
		if (a.Count != b.Count) return false;
		foreach (var kv in a)
			if (!b.TryGetValue(kv.Key, out V v) || !EqualityComparer<V>.Default.Equals(v, kv.Value)) return false;
		return true;
	}

	static void runFor(SurvivalWorld w, float seconds) {
		for (float t = 0; t < seconds; t += 0.5f) w.tick(0.5f, new Activity());
	}

	// Stand a little west of a point (metres), on the ground.
	static void standNear(SurvivalWorld w, double x, double z) {
		long cx = (long)floor(x / world.kCellM) - 3, cz = (long)floor(z / world.kCellM);
		w.player().pos = new DVec3((cx + 0.5) * world.kCellM, w.terrain().surfaceY(cx, cz) * kPlateM, (cz + 0.5) * world.kCellM);
	}

	// Finds a standing feature of the given kind near the player.
	static bool findNear(SurvivalWorld w, string defId, ref world.Feature @out, int radiusChunks = 4) {
		int def = g_features.find(defId);
		long pcx = floorDiv((long)floor(w.player().pos.x / world.kCellM), world.kChunkCells);
		long pcz = floorDiv((long)floor(w.player().pos.z / world.kCellM), world.kChunkCells);
		var fs = new List<world.Feature>();
		for (int r = 0; r <= radiusChunks; ++r)
			for (long i = -r; i <= r; ++i)
				for (long k = -r; k <= r; ++k) {
					if (max(llabs(i), llabs(k)) != r) continue;
					fs.Clear();
					w.standingFeatures(pcx + i, pcz + k, fs);
					foreach (var f in fs)
						if (f.def == def) {
							@out = f;
							return true;
						}
				}
		return false;
	}

	// Places the workstation in the given slot on the nearest spot that takes it, walking the player over to it (the
	// ground where a test's wanderings end up need not be flat).
	static uint placeNearby(SurvivalWorld w, int slot) {
		if (slot < 0) return 0;
		DVec3 start = w.player().pos;
		long px = (long)floor(start.x / world.kCellM);
		long pz = (long)floor(start.z / world.kCellM);
		for (int r = 3; r < 40; ++r)
			for (long dx = -r; dx <= r; ++dx)
				for (long dz = -r; dz <= r; ++dz) {
					if (max(llabs(dx), llabs(dz)) != r) continue;
					long x = px + dx, z = pz + dz;
					var c = new CellPos(x, w.terrain().surfaceY(x, z), z);
					if (r > 8) standNear(w, (x + 0.5) * world.kCellM, (z + 0.5) * world.kCellM);  // too far to reach from here
					if (w.canPlaceStation(slot, c, 0).ok) {
						int before = w.stations().Count;
						if (w.placeStation(slot, c, 0).ok && w.stations().Count == before + 1) return back(w.stations()).id;
					}
				}
		w.player().pos = start;
		return 0;
	}

	static int slotOf(SurvivalWorld w, ItemIndex it) {
		for (int i = 0; i < Inventory.kSlots; ++i)
			if (w.player().inv.slots[i].item == it) return i;
		return -1;
	}

	static void testRules() {
		CHECK(g_rules.items().Count > 30);
		CHECK(g_rules.stations().Count == 19);
		// Every catalog brick can be made from wood and from stone; boat parts from wood, by recipes of their own.
		MaterialIndex wood = g_parts.findMaterial("pb:wood"), stone = g_parts.findMaterial("pb:stone");
		for (PartIndex p = 0; p < g_parts.parts().Count; ++p) {
			CHECK(g_rules.partProcess(p, wood) < g_rules.processes().Count);
			if (g_parts.part(p).category == "Boat") CHECK(g_rules.partProcess(p, stone) == g_rules.processes().Count);
			else CHECK(g_rules.partProcess(p, stone) < g_rules.processes().Count);
		}
		{
			ProcessDef sail = g_rules.process(g_rules.partProcess(g_parts.findPart("pb:sail"), wood));
			CHECK(sail.isPart && g_rules.station(sail.station).id == "pb:workbench" && sail.inputs.Count == 3);
			CHECK(sail.inputs[0].item == item("pb:fiber") && sail.inputs[0].count == 18);
			CHECK(sail.outputs.Count == 1 && sail.outputs[0].part == g_parts.findPart("pb:sail"));
		}
		// A 2 x 4 brick is 24 cells: 4 planks of wood.
		ProcessDef b = g_rules.process(g_rules.partProcess(g_parts.findPart("pb:brick_2x4"), wood));
		CHECK(b.inputs.Count == 1 && b.inputs[0].item == item("pb:plank") && b.inputs[0].count == 4);
		CHECK(g_rules.station(b.station).id == "pb:workbench");
		// Plastic isn't made in survival yet.
		CHECK(g_rules.partProcess(g_parts.findPart("pb:brick_2x4"), g_parts.findMaterial("pb:abs")) == g_rules.processes().Count);
		CHECK(g_rules.digItem(world.Mat.Grass) == item("pb:dirt"));
		CHECK(g_rules.item(item("pb:campfire")).placesStation == g_rules.findStation("pb:campfire"));
		CHECK(g_rules.item(item("pb:dirt")).placesTerrain);
	}

	static void testInventory() {
		var inv = new Inventory(g_rules);
		CHECK(inv.add(item("pb:stone"), 120) == 0);
		CHECK(inv.count(item("pb:stone")) == 120);
		CHECK(inv.slots[0].count == 50 && inv.slots[2].count == 20);
		CHECK(!inv.remove(item("pb:stone"), 121));
		CHECK(inv.remove(item("pb:stone"), 70));
		CHECK(inv.count(item("pb:stone")) == 50);
		// Tools don't stack and come with full durability; the best one is chosen.
		inv.add(item("pb:stone_axe"), 2);
		inv.add(item("pb:copper_axe"), 1);
		CHECK(inv.count(item("pb:stone_axe")) == 2);
		int best = inv.bestTool("axe");
		CHECK(best >= 0 && inv.slots[best].item == item("pb:copper_axe"));
		CHECK(inv.slots[best].durability == 200);
		CHECK(!inv.wear(best, 199));
		CHECK(inv.wear(best, 1));
		CHECK(inv.count(item("pb:copper_axe")) == 0);
		// A full pack refuses more.
		var full = new Inventory(g_rules);
		CHECK(full.add(item("pb:log"), 20 * Inventory.kSlots + 5) == 5);
		CHECK(full.room(item("pb:log")) == 0);
	}

	static void testNeeds() {
		var n = new Needs();
		var mild = new Exposure();
		mild.airC = 18;
		for (int i = 0; i < 60 * 10; ++i) updateNeeds(ref n, Difficulty.Normal, mild, 1.0f);  // ten minutes
		CHECK(n.hunger < 95 && n.hunger > 80);
		CHECK(n.thirst < n.hunger);
		CHECK(n.health == 100);
		// Relaxed drains slower than Demanding.
		Needs a = new Needs(), b = new Needs();
		for (int i = 0; i < 600; ++i) {
			updateNeeds(ref a, Difficulty.Relaxed, mild, 1.0f);
			updateNeeds(ref b, Difficulty.Demanding, mild, 1.0f);
		}
		CHECK(a.hunger > b.hunger && a.thirst > b.thirst);
		// Freezing hurts once warmth is gone; a fire saves you.
		var cold = new Needs();
		var arctic = new Exposure();
		arctic.airC = -20;
		for (int i = 0; i < 60 * 5; ++i) updateNeeds(ref cold, Difficulty.Normal, arctic, 1.0f);
		CHECK(cold.warmth == 0);
		CHECK(cold.health < 100);
		arctic.fireC = 40;
		for (int i = 0; i < 60; ++i) updateNeeds(ref cold, Difficulty.Normal, arctic, 1.0f);
		CHECK(cold.warmth > 50);
		// Starving to death.
		var s = new Needs();
		s.hunger = 0;
		s.thirst = 0;
		for (int i = 0; i < 60 * 30 && s.alive(); ++i) updateNeeds(ref s, Difficulty.Normal, mild, 1.0f);
		CHECK(!s.alive());
	}

	static void testNutrition() {
		// Every food that fills you feeds at least one food group; water only quenches.
		var sources = new NutrientSet();
		foreach (var d in g_rules.items()) {
			if (!d.isFood) continue;
			if (d.food.hunger > 0) {
				if (!d.food.nourishes()) printf("%s fills you but feeds no food group\n", d.id);
				CHECK(d.food.nourishes());
			}
			for (int i = 0; i < kNutrients; ++i)
				if (d.food.nutrients[i] >= 5) sources[i] += 1;
		}
		// Every group has several real sources, so no one food is the answer.
		for (int i = 0; i < kNutrients; ++i) {
			if (sources[i] < 3) printf("only %d foods give %s\n", (int)sources[i], nutrientId((Nutrient)i));
			CHECK(sources[i] >= 3);
		}
		// No single raw food covers all four groups.
		foreach (var d in g_rules.items()) {
			if (!d.isFood) continue;
			int groups = 0;
			for (int i = 0; i < kNutrients; ++i) groups += d.food.nutrients[i] >= 5 ? 1 : 0;
			CHECK(groups < 4);
		}
		// The new dishes are cooked at a campfire.
		foreach (string id in new[] { "bake_flatbread", "roast_roots", "cook_meat_stew", "cook_root_stew" }) {
			CHECK(proc(id) < g_rules.processes().Count);
			if (proc(id) < g_rules.processes().Count) CHECK(g_rules.station(g_rules.process(proc(id)).station).id == "pb:campfire");
		}
		// Names round-trip.
		for (int i = 0; i < kNutrients; ++i) {
			Nutrient n = default;
			CHECK(nutrientFromId(nutrientId((Nutrient)i), ref n) && n == (Nutrient)i);
			CHECK(nutrientName((Nutrient)i).Length > 2 && dietLowTag((Nutrient)i).Length > 2);
		}
		Nutrient bad = default;
		CHECK(!nutrientFromId("vitamins", ref bad));

		// The diet runs down slowly; harder settings drain it faster.
		var mild = new Exposure();
		mild.airC = 18;
		Needs r = new Needs(), nm = new Needs(), dm = new Needs();
		for (int i = 0; i < 60 * 20; ++i) {
			updateNeeds(ref r, Difficulty.Relaxed, mild, 1.0f);
			updateNeeds(ref nm, Difficulty.Normal, mild, 1.0f);
			updateNeeds(ref dm, Difficulty.Demanding, mild, 1.0f);
		}
		CHECK(r[Nutrient.Protein] > nm[Nutrient.Protein] && nm[Nutrient.Protein] > dm[Nutrient.Protein]);
		CHECK(nm[Nutrient.Starch] < 70 && nm[Nutrient.Starch] > 40);
		// Work burns it faster.
		Needs idle = new Needs(), busy = new Needs();
		Exposure working = mild;
		working.working = true;
		for (int i = 0; i < 600; ++i) {
			updateNeeds(ref idle, Difficulty.Normal, mild, 1.0f);
			updateNeeds(ref busy, Difficulty.Normal, working, 1.0f);
		}
		CHECK(busy[Nutrient.Fat] < idle[Nutrient.Fat]);

		// Well fed: everything at or above half.
		var fed = new Needs();
		fed.diet = new NutrientSet(80, 80, 80, 80);
		DietState ds = dietState(fed);
		CHECK(ds.wellFed && ds.lowCount() == 0 && ds.regen > 1 && ds.stamina > 1 && ds.hunger < 1);
		CHECK(ds.strike == 1 && ds.work == 1 && ds.cold == 1);
		// Each low group has its own cost.
		DietState lowOnly(Nutrient n) {
			var x = new Needs();
			x.diet = new NutrientSet(60, 60, 60, 60);
			x[n] = 10;
			return dietState(x);
		}
		ds = lowOnly(Nutrient.Protein);
		CHECK(!ds.wellFed && ds.lowCount() == 1 && ds.low[0] && ds.strike < 1 && ds.work < 1 && ds.stamina == 1);
		ds = lowOnly(Nutrient.Starch);
		CHECK(ds.stamina < 1 && ds.strike == 1);
		ds = lowOnly(Nutrient.Produce);
		CHECK(ds.regen == 0);
		ds = lowOnly(Nutrient.Fat);
		CHECK(ds.cold > 1);

		// A well-fed player heals; one living on meat alone doesn't (no fruit and greens), and an empty group hurts.
		Needs good = new Needs(), meatOnly = new Needs(), empty = new Needs();
		good.health = meatOnly.health = 60;
		good.diet = new NutrientSet(90, 90, 90, 90);
		meatOnly.diet = new NutrientSet(90, 30, 10, 60);
		empty.diet = new NutrientSet(90, 90, 0, 90);
		for (int i = 0; i < 120; ++i) {
			updateNeeds(ref good, Difficulty.Normal, mild, 1.0f);
			updateNeeds(ref meatOnly, Difficulty.Normal, mild, 1.0f);
			updateNeeds(ref empty, Difficulty.Normal, mild, 1.0f);
		}
		CHECK(good.health > 60);
		CHECK(meatOnly.health == 60);
		CHECK(empty.health < 100);
		// Relaxed: an empty group stops you healing but never hurts.
		var relaxed = new Needs();
		relaxed.diet = new NutrientSet(0, 0, 0, 0);
		for (int i = 0; i < 600; ++i) updateNeeds(ref relaxed, Difficulty.Relaxed, mild, 1.0f);
		CHECK(relaxed.health == 100);
		// Low fat: you chill faster.
		Needs warmFat = new Needs(), coldFat = new Needs();
		coldFat.diet = new NutrientSet(60, 60, 60, 5);
		warmFat.diet = new NutrientSet(60, 60, 60, 60);
		var chilly = new Exposure();
		chilly.airC = 0;
		for (int i = 0; i < 60; ++i) {
			updateNeeds(ref warmFat, Difficulty.Normal, chilly, 1.0f);
			updateNeeds(ref coldFat, Difficulty.Normal, chilly, 1.0f);
		}
		CHECK(coldFat.warmth < warmFat.warmth);

		// Variety: each repeat fills less, down to a floor; harder settings tire of food faster.
		CHECK(varietyFactor(0, Difficulty.Normal) == 1.0f);
		CHECK(varietyFactor(1, Difficulty.Normal) < 1.0f && varietyFactor(2, Difficulty.Normal) < varietyFactor(1, Difficulty.Normal));
		CHECK(varietyFactor(100, Difficulty.Normal) == 0.25f);
		CHECK(varietyFactor(2, Difficulty.Relaxed) > varietyFactor(2, Difficulty.Demanding));
		CHECK(mealWeight(2) < mealWeight(32));
		// Fatigue fades away.
		var f = newMap<float>();
		f["pb:berries"] = 2.0f;
		f["pb:nuts"] = 0.2f;
		fadeFatigue(f, Difficulty.Normal, 60 * 5);
		CHECK(!f.ContainsKey("pb:nuts") && f.ContainsKey("pb:berries") && f["pb:berries"] < 2.0f);
		fadeFatigue(f, Difficulty.Normal, 60 * 60);
		CHECK(f.Count == 0);
		// However much you binge, it's back to normal within the hour.
		for (int i = 0; i < 40; ++i) addMeal(f, "pb:cooked_meat", 32, Difficulty.Normal);
		CHECK(varietyFactor(f["pb:cooked_meat"], Difficulty.Normal) == 0.25f);
		fadeFatigue(f, Difficulty.Normal, 60 * 60);
		CHECK(f.Count == 0);
	}

	// Features far out need no ground made (0.16.2): their look comes with them, and only a dig takes one away.
	static void testFeatureGround() {
		var info = new WorldInfo();
		info.name = "Ground";
		info.gen.seed = 2024;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		DVec3 p = w.player().pos;
		// 2 km away: nothing has made that ground.
		long cx = floorDiv((long)floor((p.x + 2000) / world.kCellM), world.kChunkCells);
		long cz = floorDiv((long)floor(p.z / world.kCellM), world.kChunkCells);
		var fs = new List<world.Feature>();
		long at = cx;
		for (; at < cx + 40 && fs.Count == 0; ++at) {
			w.standingFeatures(at, cz, fs);
			fs.RemoveAll(ff => ff.y <= 0);
		}
		--at;
		CHECK(fs.Count != 0);
		if (fs.Count == 0) return;
		CHECK(w.terrain().cachedChunk(at, cz) == null);  // looked at without being made
		world.Feature f = fs[0];
		world.Feature g = f;
		w.seasonLook(ref g);
		CHECK(g.leaves == f.leaves && g.inSeason == f.inSeason);
		CHECK(w.terrain().cachedChunk(at, cz) == null);
		bool listed() {
			var now = new List<world.Feature>();
			w.standingFeatures(at, cz, now);
			foreach (world.Feature n in now)
				if (n.id == f.id) return true;
			return false;
		}
		long x = (long)floor(f.x / world.kCellM), z = (long)floor(f.z / world.kCellM);
		long y = (long)floor((f.y - 0.01) / kPlateM);
		CHECK(w.terrain().solid(x, y, z));  // it stands on its column's top cell
		w.terrain().setCell(x, y, z, world.Mat.Air);
		CHECK(!listed());  // dug out from under it
		w.terrain().setCell(x, y, z, world.Mat.Dirt);
		CHECK(listed());  // filled back in
	}

	static void testPlayThrough() {
		var info = new WorldInfo();
		info.name = "Test";
		info.gen.seed = 2024;
		info.difficulty = Difficulty.Normal;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		Player pl = w.player();
		CHECK(pl.pos.y > 0);
		CHECK(abs(w.timeOfDay() - 0.30f) < 0.01f);
		CHECK(w.day() == 1);

		// ---- Bare hands: sticks ----
		world.Feature f = new world.Feature();
		bool found = findNear(w, "fallen_branch", ref f);
		CHECK(found);
		if (found) {
			standNear(w, f.x, f.z);
			float secs = 0;
			CHECK(w.canHarvest(f.id, ref secs).ok);
			CHECK(secs > 0 && secs < 5);
			CHECK(w.harvest(f.id).ok);
			CHECK(pl.inv.count(item("pb:stick")) >= 2);
			CHECK(!w.canHarvest(f.id).ok);  // gone until it grows back
			runFor(w, (float)(2.1 * w.daySeconds()));
			pl.needs = new Needs();
			CHECK(w.canHarvest(f.id).ok);   // regrows after two days
			pl.pos.x += 50;
			CHECK(!w.canHarvest(f.id).ok);  // out of reach
			pl.pos.x -= 50;
		}
		// The rest of the stone-age kit, without walking all over the map.
		pl.inv.add(item("pb:fiber"), 30);
		pl.inv.add(item("pb:stone"), 40);
		pl.inv.add(item("pb:stick"), 20);
		pl.inv.add(item("pb:flint"), 2);

		// ---- Hand crafting ----
		CHECK(!w.canQueue(0, proc("split_planks"), 1).ok);  // needs a workbench
		CHECK(w.queue(0, proc("twist_cordage"), 9).ok);
		CHECK(pl.inv.count(item("pb:fiber")) == 3);        // taken when queued
		runFor(w, 3 * 9 + 1);
		CHECK(pl.inv.count(item("pb:cordage")) == 9);
		CHECK(w.queue(0, proc("make_stone_axe"), 1).ok);
		CHECK(w.queue(0, proc("make_stone_pick"), 1).ok);
		CHECK(w.queue(0, proc("make_stone_hammer"), 1).ok);
		CHECK(w.queue(0, proc("knap_flint_knife"), 1).ok);
		// Cancelling gives the materials back.
		CHECK(w.queue(0, proc("twist_cordage"), 1).ok);
		CHECK(pl.inv.count(item("pb:fiber")) == 0);
		CHECK(!w.canQueue(0, proc("twist_cordage"), 1).ok);  // nothing left to twist
		CHECK(w.cancel(0, pl.handQueue.Count - 1).ok);
		CHECK(pl.inv.count(item("pb:fiber")) == 3);
		runFor(w, 30);
		CHECK(pl.inv.bestTool("axe") >= 0 && pl.inv.bestTool("pick") >= 0 && pl.inv.bestTool("hammer") >= 0 &&
		      pl.inv.bestTool("knife") >= 0);

		// ---- Trees need the axe ----
		if (findNear(w, "tree_broadleaf", ref f) || findNear(w, "tree_conifer", ref f) || findNear(w, "tree_jungle", ref f) ||
		    findNear(w, "tree_palm", ref f) || findNear(w, "tree_acacia", ref f)) {
			standNear(w, f.x, f.z);
			int axe = pl.inv.bestTool("axe");
			ItemStack saved = pl.inv.slots[axe];
			pl.inv.slots[axe] = new ItemStack();
			CHECK(!w.canHarvest(f.id).ok);
			pl.inv.slots[axe] = saved;
			CHECK(w.harvest(f.id).ok);
			CHECK(pl.inv.count(item("pb:log")) >= 2);
			CHECK(pl.inv.slots[axe].durability < saved.durability);
		} else {
			CHECK(false);  // a tree near spawn
		}
		pl.inv.add(item("pb:log"), 12);

		// ---- Digging ----
		{
			long x = (long)floor(pl.pos.x / world.kCellM) + 2;
			long z = (long)floor(pl.pos.z / world.kCellM);
			long top = w.terrain().surfaceY(x, z) - 1;
			var c = new CellPos(x, top, z);
			world.Mat m = w.terrain().cell(x, top, z);
			Result can = w.canDig(c);
			if (!can.ok) printf("can't dig at the test spot: %s\n", can.message);
			if (can.ok) {
				int before = pl.inv.count(g_rules.digItem(m));
				CHECK(w.dig(c).ok);
				CHECK(w.terrain().cell(x, top, z) == world.Mat.Air);
				CHECK(pl.inv.count(g_rules.digItem(m)) == before + 1);
				// Put it back.
				CHECK(w.placeTerrain(c, slotOf(w, g_rules.digItem(m))).ok);
				CHECK(w.terrain().solid(x, top, z));
			}
			// Deep stone needs a pick.
			var deep = new CellPos(x, top - 30, z);
			for (long y = top - 29; y <= top; ++y) w.terrain().setCell(x, y, z, world.Mat.Air);  // a shaft
			int pick = pl.inv.bestTool("pick");
			ItemStack saved = pl.inv.slots[pick];
			pl.inv.slots[pick] = new ItemStack();
			DVec3 up = pl.pos;
			pl.pos = new DVec3((x + 0.5) * world.kCellM, (top - 29) * kPlateM, (z + 0.5) * world.kCellM);  // down the shaft
			CHECK(w.terrain().cell(x, top - 30, z) == world.Mat.Stone);
			CHECK(!w.canDig(deep).ok);
			pl.inv.slots[pick] = saved;
			CHECK(w.canDig(deep).ok);
			pl.pos = up;
		}

		// ---- Workbench and wooden parts ----
		CHECK(w.queue(0, proc("build_workbench"), 1).ok);
		CHECK(w.queue(0, proc("build_campfire"), 1).ok);
		runFor(w, 20);
		int benchSlot = slotOf(w, item("pb:workbench"));
		CHECK(benchSlot >= 0);
		uint bench = placeNearby(w, benchSlot);
		CHECK(bench != 0);
		if (bench != 0) {
			CHECK(w.queue(bench, proc("split_planks"), 3).ok);
			runFor(w, 16);
			CHECK(w.takeOutput(bench).ok);
			CHECK(pl.inv.count(item("pb:plank")) == 12);
			PartIndex brick = g_parts.findPart("pb:brick_2x4");
			MaterialIndex wood = g_parts.findMaterial("pb:wood");
			ProcessIndex make = g_rules.partProcess(brick, wood);
			CHECK(!w.canQueue(0, make, 1).ok);  // parts are made at the bench, not by hand
			CHECK(w.queue(bench, make, 2).ok);
			runFor(w, 20);
			CHECK(w.takeOutput(bench).ok);
			CHECK(pl.inv.partCount(brick, wood) == 2);
			CHECK(pl.inv.count(item("pb:plank")) == 4);

			// Build on the terrain: snap to the ground's studs a few cells away.
			var g = new HeldGroup();
			g.parts.Add(new PartInstance(0, brick, 0, new IVec3(0, 0, 0), default, 0, wood, 0));
			g.normalize(g_parts);
			long px = (long)floor(pl.pos.x / world.kCellM);
			long pz = (long)floor(pl.pos.z / world.kCellM);
			bool built = false;
			string why = "";
			// Somewhere flat enough for a brick within a few metres (the ground is a slope in places).
			for (long dx = -10; dx <= 10 && !built; ++dx)
				for (long dz = -10; dz <= 10 && !built; ++dz) {
					if (max(llabs(dx), llabs(dz)) < 4) continue;
					long x = px + dx, zz = pz + dz;
					var hit = new RayHit();
					hit.part = kGround;
					hit.face = Dir.PosY;
					long y = w.terrain().surfaceY(x, zz);
					hit.point = new DVec3((double)(x * 10 + 5), (double)(y * 4), (double)(zz * 10 + 5));
					PlacementTry t = findPlacement(w.scene(), g, hit, new PlacerOptions());
					if (!t.valid) continue;
					PartInstance pp = placedParts(g, t.offset)[0];
					pp.material = wood;
					Result r = w.placePart(pp);
					built = r.ok;
					why = r.message;
				}
			if (!built) printf("couldn't build: %s\n", why);
			CHECK(built);
			CHECK(w.scene().partCount() == 1);
			CHECK(pl.inv.partCount(brick, wood) == 1);
			if (built) {
				// You can't dig out the ground a part stands on; dismantling gives the part back.
				PartInstance pp = w.scene().parts()[0];
				TickBox b = w.scene().worldBounds(pp);
				var under = new CellPos(floorDiv(b.min.x, 10), floorDiv(b.min.y, 4) - 1, floorDiv(b.min.z, 10));
				CHECK(!w.canDig(under).ok);
				CHECK(w.dismantle(pp.id).ok);
				CHECK(pl.inv.partCount(brick, wood) == 2);
				CHECK(w.scene().partCount() == 0);
			}
			// A station with work queued can't be picked up.
			CHECK(w.queue(bench, proc("split_planks"), 1).ok);
			CHECK(!w.pickUpStation(bench).ok);
			runFor(w, 6);
			w.takeOutput(bench);
		}

		// ---- Fire: fuel, light, charcoal, warmth ----
		uint fire = placeNearby(w, slotOf(w, item("pb:campfire")));
		CHECK(fire != 0);
		if (fire != 0) {
			CHECK(!w.setLit(fire, true).ok);  // no fuel
			CHECK(w.queue(fire, proc("burn_charcoal"), 2).ok);
			runFor(w, 40);
			CHECK(w.station(fire).output.empty());  // not lit: nothing happens
			CHECK(w.addFuel(fire, slotOf(w, item("pb:log")), 3).ok);
			CHECK(w.setLit(fire, true).ok);
			CHECK(w.fireWarmth(w.stationCenter(w.station(fire))) > 10);
			runFor(w, 61);
			CHECK(w.takeOutput(fire).ok);
			CHECK(pl.inv.count(item("pb:charcoal")) == 6);
			// Fuel burns down and the fire goes out by itself.
			runFor(w, 3 * 90);
			CHECK(!w.station(fire).lit);
		}

		// ---- Metal: stoneworking bench, furnace, casting ----
		pl.inv.add(item("pb:clay"), 20);
		pl.inv.add(item("pb:stone"), 30);
		pl.inv.add(item("pb:copper_ore"), 12);
		pl.inv.add(item("pb:tin_ore"), 2);
		pl.inv.add(item("pb:charcoal"), 10);
		pl.needs = new Needs();
		if (bench != 0) {
			CHECK(w.queue(bench, proc("build_stoneworking_bench"), 1).ok);
			runFor(w, 16);
			w.takeOutput(bench);
		}
		uint mason = placeNearby(w, slotOf(w, item("pb:stoneworking_bench")));
		CHECK(mason != 0);
		if (mason != 0) {
			CHECK(w.queue(mason, proc("build_furnace"), 1).ok);
			CHECK(w.queue(mason, proc("build_casting_station"), 1).ok);
			runFor(w, 41);
			CHECK(w.takeOutput(mason).ok);
		}
		uint furnace = placeNearby(w, slotOf(w, item("pb:furnace")));
		CHECK(furnace != 0);
		if (furnace != 0) {
			CHECK(w.queue(furnace, proc("smelt_copper"), 5).ok);
			CHECK(w.queue(furnace, proc("smelt_tin"), 1).ok);
			CHECK(w.addFuel(furnace, slotOf(w, item("pb:charcoal")), 2).ok);
			CHECK(w.setLit(furnace, true).ok);
			runFor(w, 181);
			CHECK(w.takeOutput(furnace).ok);
			CHECK(pl.inv.count(item("pb:copper_ingot")) == 5);
			CHECK(pl.inv.count(item("pb:tin_ingot")) == 1);
			CHECK(w.queue(furnace, proc("alloy_bronze"), 1).ok);
			w.addFuel(furnace, slotOf(w, item("pb:charcoal")), 1);
			w.setLit(furnace, true);
			runFor(w, 41);
			w.takeOutput(furnace);
			CHECK(pl.inv.count(item("pb:bronze_ingot")) == 5);
			CHECK(pl.inv.count(item("pb:copper_ingot")) == 1);
		}
		// The casting station only works next to a lit furnace: stand by the furnace so it lands within reach of it.
		{
			Station fs = w.station(furnace);
			if (fs != null) standNear(w, (fs.cell.x + 0.5) * world.kCellM, (fs.cell.z + 0.5) * world.kCellM);
		}
		uint cast = placeNearby(w, slotOf(w, item("pb:casting_station")));
		CHECK(cast != 0);
		if (cast != 0 && furnace != 0) {
			CHECK(w.queue(cast, proc("cast_bronze_pick"), 1).ok);
			DVec3 a = w.stationCenter(w.station(cast)), b = w.stationCenter(w.station(furnace));
			bool close = hypot(a.x - b.x, a.z - b.z) <= 4 && abs(a.y - b.y) < 2;
			w.addFuel(furnace, slotOf(w, item("pb:charcoal")), 2);
			w.setLit(furnace, false);
			string why = "";
			CHECK(!w.stationWorking(w.station(cast), ref why));
			CHECK(why.Contains("Furnace"));
			w.setLit(furnace, true);
			printf("casting station %s the furnace\n", close ? "is next to" : "is not next to");
			if (close) {
				CHECK(w.stationWorking(w.station(cast)));
				runFor(w, 16);
				w.takeOutput(cast);
				CHECK(pl.inv.count(item("pb:bronze_pick")) == 1);
			}
		}

		// ---- Eating, needs over time, death ----
		pl.inv.add(item("pb:berries"), 5);
		pl.needs.hunger = 50;
		CHECK(w.consume(slotOf(w, item("pb:berries"))).ok);
		CHECK(pl.needs.hunger == 56);
		CHECK(!w.consume(slotOf(w, item("pb:stone"))).ok);
		pl.needs.hunger = 0;
		pl.needs.thirst = 0;
		runFor(w, 60 * 15);
		CHECK(pl.dead);
		int logs = pl.inv.count(item("pb:log"));
		w.respawn();
		CHECK(!pl.dead && pl.needs.health == 100);
		CHECK(pl.inv.count(item("pb:log")) == logs);  // Normal keeps your pack

		// ---- Eating the same food again fills less; a varied diet keeps you well ----
		{
			pl.inv.add(item("pb:cooked_meat"), 6);
			pl.fatigue.Clear();
			var gains = new List<float>();
			for (int i = 0; i < 5; ++i) {
				pl.needs.hunger = 10;
				Result r = w.consume(slotOf(w, item("pb:cooked_meat")));
				CHECK(r.ok);
				gains.Add(pl.needs.hunger - 10);
				if (i == 4) CHECK(r.message.Contains("sick of") || r.message.Contains("%"));
			}
			CHECK(gains[0] == 32);
			for (int i = 1; i < gains.Count; ++i) CHECK(gains[i] <= gains[i - 1]);
			CHECK(gains[1] < gains[0] && gains[2] < gains[1] && gains[4] >= 32 * 0.25f - 0.01f);
			CHECK(w.variety(item("pb:cooked_meat")) < 0.5f);
			// Something else is still a full meal.
			pl.inv.add(item("pb:flatbread"), 1);
			CHECK(w.variety(item("pb:flatbread")) == 1.0f);
			pl.needs.hunger = 10;
			CHECK(w.consume(slotOf(w, item("pb:flatbread"))).ok);
			CHECK(pl.needs.hunger == 28);
			// Full of food, but short of greens: you can still eat them.
			pl.inv.add(item("pb:wild_greens"), 1);
			pl.needs.hunger = 100;
			pl.needs[Nutrient.Produce] = 20;
			CHECK(w.consume(slotOf(w, item("pb:wild_greens"))).ok);
			CHECK(pl.needs[Nutrient.Produce] == 32);
			pl.inv.add(item("pb:berries"), 1);
			pl.needs[Nutrient.Produce] = 100;
			pl.needs[Nutrient.Starch] = 100;
			pl.needs.thirst = 100;
			CHECK(!w.consume(slotOf(w, item("pb:berries"))).ok);  // nothing it gives is wanted: full
			// A stew feeds every group and gives the pot back.
			pl.inv.add(item("pb:meat_stew"), 1);
			int pots = pl.inv.count(item("pb:fired_pot"));
			pl.needs.hunger = 20;
			pl.needs.diet = new NutrientSet(20, 20, 20, 20);
			CHECK(w.consume(slotOf(w, item("pb:meat_stew"))).ok);
			for (int i = 0; i < kNutrients; ++i) CHECK(pl.needs.diet[i] > 20);
			CHECK(pl.inv.count(item("pb:fired_pot")) == pots + 1);
			// The fatigue fades with time.
			float tired = w.variety(item("pb:cooked_meat"));
			runFor(w, 60 * 20);
			CHECK(!pl.dead && w.variety(item("pb:cooked_meat")) > tired);
			// Weak from too little protein: blows and work are slower.
			pl.needs = new Needs();
			pl.needs[Nutrient.Protein] = 5;
			CHECK(dietState(pl.needs).work < 1);
			pl.needs = new Needs();
			// Something to save: a little fatigue and a lean diet.
			pl.fatigue["pb:berries"] = 1.5f;
			pl.needs.diet = new NutrientSet(41, 32, 23, 14);
		}

		// ---- Save and load ----
		// Something built, so the build file has content.
		{
			PartIndex plate = g_parts.findPart("pb:plate_2x4");
			MaterialIndex stone = g_parts.findMaterial("pb:stone");
			pl.inv.addPart(plate, stone, 3);
			var g = new HeldGroup();
			g.parts.Add(new PartInstance(0, plate, 0, new IVec3(0, 0, 0), default, 0, stone, 0));
			g.normalize(g_parts);
			long x = (long)floor(pl.pos.x / world.kCellM) + 5;
			long z = (long)floor(pl.pos.z / world.kCellM);
			for (long dz = -6; dz <= 6 && w.scene().partCount() == 0; ++dz) {
				var hit = new RayHit();
				hit.part = kGround;
				hit.face = Dir.PosY;
				hit.point = new DVec3((double)(x * 10 + 5), (double)(w.terrain().surfaceY(x, z + dz) * 4), (double)((z + dz) * 10 + 5));
				PlacementTry t = findPlacement(w.scene(), g, hit, new PlacerOptions());
				if (t.valid) {
					PartInstance pp = placedParts(g, t.offset)[0];
					pp.material = stone;
					w.placePart(pp);
				}
			}
			CHECK(w.scene().partCount() == 1);
		}
		string dir = "build/test_world";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		if (errors.Length != 0) printf("save: %s\n", errors);
		var info2 = new WorldInfo();
		double t2 = 0;
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
		CHECK(info2.name == "Test" && info2.gen.seed == 2024 && info2.difficulty == Difficulty.Normal);
		CHECK(abs(t2 - w.time()) < 1e-6);
		var w2 = new SurvivalWorld(g_rules, g_features, info2);
		errors = "";
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("load: %s\n", errors);
		CHECK(w2.stations().Count == w.stations().Count);
		for (int i = 0; i < w.stations().Count && i < w2.stations().Count; ++i) {
			CHECK(w2.stations()[i].id == w.stations()[i].id && w2.stations()[i].def == w.stations()[i].def);
			CHECK(w2.stations()[i].cell == w.stations()[i].cell);
			CHECK(w2.stations()[i].queue.Count == w.stations()[i].queue.Count);
			CHECK(w2.stations()[i].lit == w.stations()[i].lit);
		}
		for (int i = 0; i < Inventory.kSlots; ++i) {
			CHECK(w2.player().inv.slots[i].item == pl.inv.slots[i].item);
			CHECK(w2.player().inv.slots[i].count == pl.inv.slots[i].count);
		}
		CHECK(sameMap(w2.player().inv.parts, pl.inv.parts));
		for (int i = 0; i < kNutrients; ++i) CHECK(abs(w2.player().needs.diet[i] - pl.needs.diet[i]) < 1e-3f);
		CHECK(w2.player().fatigue.ContainsKey("pb:berries") && abs(w2.player().fatigue["pb:berries"] - pl.fatigue["pb:berries"]) < 1e-3f);
		CHECK(w2.scene().partCount() == 1);
		CHECK(w2.scene().stateHash() == w.scene().stateHash());
		CHECK(abs(w2.player().pos.x - pl.pos.x) < 1e-9);
		CHECK(w2.terrain().edits().Count == w.terrain().edits().Count);
		// Saving again gives the same bytes.
		CHECK(w2.save(dir + "_2", ref errors));
		CHECK(slurp(dir + "/terrain.json").Length != 0);
		CHECK(sameBytes(slurp(dir + "/terrain.json"), slurp(dir + "_2/terrain.json")));
		CHECK(sameBytes(slurp(dir + "/build.pbb"), slurp(dir + "_2/build.pbb")));
		CHECK(sameBytes(slurp(dir + "/world.json"), slurp(dir + "_2/world.json")));
		removeAll(dir);
		removeAll(dir + "_2");
	}

	static void testDemandingDeath() {
		var info = new WorldInfo();
		info.gen.seed = 5;
		info.difficulty = Difficulty.Demanding;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		w.player().inv.add(item("pb:log"), 5);
		w.player().needs.health = 0.5f;
		w.player().needs.hunger = 0;
		runFor(w, 30);
		CHECK(w.player().dead);
		w.respawn();
		CHECK(w.player().inv.count(item("pb:log")) == 0);  // Demanding: you lose your pack
	}

	static void tickFine(SurvivalWorld w, float seconds) => tickFine(w, seconds, new Activity());
	static void tickFine(SurvivalWorld w, float seconds, Activity a) {
		for (float t = 0; t < seconds; t += 0.05f) w.tick(0.05f, a);
	}

	static DVec3 eyeOf(SurvivalWorld w) => new DVec3(w.player().pos.x, w.player().pos.y + 1.62, w.player().pos.z);

	static DVec3 aimAt(SurvivalWorld w, uint id) {
		DVec3 e = eyeOf(w), c = w.life().center(w.life().find(id));
		double l = sqrt((c.x - e.x) * (c.x - e.x) + (c.y - e.y) * (c.y - e.y) + (c.z - e.z) * (c.z - e.z));
		return new DVec3((c.x - e.x) / l, (c.y - e.y) / l, (c.z - e.z) / l);
	}

	// Puts an animal a few metres in front of the player (+z), on the ground.
	static uint placeAnimal(SurvivalWorld w, string species, double ahead) {
		DVec3 p = w.player().pos;
		double x = p.x, z = p.z + ahead;
		double y = (double)w.terrain().surfaceY((long)floor(x / world.kCellM), (long)floor(z / world.kCellM)) * kPlateM;
		return w.life().spawn(g_species.find(species), new DVec3(x, y, z));
	}

	static void clearAnimals(SurvivalWorld w) {
		w.life().autoSpawn = false;
		w.safeRadius = 0;  // these tests want enemies right at the spawn
		var ids = new List<uint>();
		foreach (var c in w.life().creatures()) ids.Add(c.id);
		foreach (var id in ids) w.life().remove(id);
	}

	static void testWildlife() {
		// Every item an animal leaves exists.
		foreach (var d in g_species.defs())
			foreach (var dr in d.drops) CHECK(g_rules.findItem(dr.item) != kNoItem);
		CHECK(g_rules.weapon(item("pb:flint_spear")).damage > g_rules.weapon(item("pb:flint_knife")).damage);
		CHECK(g_rules.weapon(item("pb:flint_spear")).reach > g_rules.weapon(kNoItem).reach);
		CHECK(g_rules.weapon(item("pb:bronze_spear")).damage > g_rules.weapon(item("pb:flint_spear")).damage);

		var info = new WorldInfo();
		info.gen.seed = 2024;
		info.gen.generatorVersion = 3;  // animals placed a few metres ahead need open ground: a known start (0.15.0 worlds)
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		CHECK(w.life() != null);
		// Animals come out around you, on dry ground.
		tickFine(w, 2.0f);
		CHECK(w.life().creatures().Count > 3);
		foreach (var c in w.life().creatures()) {
			life.SpeciesDef sd = g_species.def(c.species);
			if (sd.flies() || sd.has(life.kSwim)) continue;  // birds take to the air and the water (checked in life_tests)
			long x = (long)floor(c.pos.x / world.kCellM), z = (long)floor(c.pos.z / world.kCellM);
			CHECK(abs(c.pos.y - w.terrain().surfaceY(x, z) * kPlateM) < 0.7);
			CHECK(!w.terrain().water(x, w.terrain().surfaceY(x, z), z));
		}

		// ---- Hunting: a spear into a sleeping deer ----
		clearAnimals(w);
		Player pl = w.player();
		pl.inv.clear();
		pl.inv.add(item("pb:flint_spear"), 1);
		pl.hotbar = slotOf(w, item("pb:flint_spear"));
		uint deer = placeAnimal(w, "pb:deer", 2.6);
		w.life().findMut(deer).mode = life.Mode.Sleep;
		w.life().findMut(deer).hold = 100;
		CHECK(w.canStrike(deer, eyeOf(w), aimAt(w, deer)).ok);
		CHECK(!w.canStrike(deer, eyeOf(w), new DVec3(0, 0, -1)).ok);  // looking the other way
		Result r = w.strike(deer, eyeOf(w), aimAt(w, deer));
		CHECK(r.ok && r.message.Contains("killed the deer"));
		CHECK(!w.life().find(deer).alive());
		CHECK(pl.inv.slots[pl.hotbar].durability > 0);  // the spear wore a little
		bool hitEvent = false;
		foreach (var h in w.takeHits()) hitEvent |= h.victim == deer && h.killed;
		CHECK(hitEvent);
		// Butchering needs a knife.
		CHECK(!w.canButcher(deer).ok && w.canButcher(deer).message.Contains("knife"));
		pl.inv.add(item("pb:flint_knife"), 1);
		float secs = 0;
		CHECK(w.canButcher(deer, ref secs).ok && secs > 1);
		CHECK(w.butcher(deer).ok);
		CHECK(w.life().find(deer) == null);
		CHECK(pl.inv.count(item("pb:raw_meat")) >= 3);
		CHECK(pl.inv.count(item("pb:hide")) >= 1);
		CHECK(pl.inv.count(item("pb:bone")) >= 1);
		CHECK(w.life().depletion(life.Ecosystem.regionAt(pl.pos.x, pl.pos.z + 2.6), g_species.find("pb:deer"), w.time(),
		                         w.daySeconds()) == 1);

		// Raw meat makes you ill; cooked meat is a good meal.
		pl.needs.health = 50;
		pl.needs.hunger = 20;
		Result ate = w.consume(slotOf(w, item("pb:raw_meat")));
		CHECK(ate.ok && ate.message.Contains("queasy"));
		CHECK(pl.needs.health < 50);
		pl.inv.add(item("pb:campfire"), 1);
		pl.inv.add(item("pb:log"), 2);
		uint fire = placeNearby(w, slotOf(w, item("pb:campfire")));
		CHECK(fire != 0);
		CHECK(w.addFuel(fire, slotOf(w, item("pb:log")), 2).ok);
		CHECK(w.setLit(fire, true).ok);
		CHECK(w.queue(fire, proc("roast_meat"), 2).ok);
		runFor(w, 25);
		CHECK(w.takeOutput(fire).ok);
		CHECK(pl.inv.count(item("pb:cooked_meat")) == 2);
		float hungerBefore = pl.needs.hunger;
		CHECK(w.consume(slotOf(w, item("pb:cooked_meat"))).ok);
		CHECK(pl.needs.hunger > hungerBefore + 25);

		// ---- A bear: walk up to it and it hurts ----
		pl.needs = new Needs();
		w.takeHits();
		uint bear = placeAnimal(w, "pb:bear", 3.5);
		tickFine(w, 6.0f);
		CHECK(pl.needs.health < 85);
		float normalHit = 0;
		foreach (var h in w.takeHits())
			if (h.victim == life.kPlayer && h.attacker == bear) normalHit = h.damage;
		CHECK(normalHit > 20);
		// Keep standing there and it kills you.
		tickFine(w, 20.0f);
		CHECK(pl.dead);
		CHECK(pl.killedBy == "Bear");
		w.respawn();
		CHECK(!pl.dead && pl.killedBy.Length == 0);

		// ---- Relaxed: animals bite softly ----
		{
			WorldInfo ri = info;
			ri.difficulty = Difficulty.Relaxed;
			var rw = new SurvivalWorld(g_rules, g_features, ri, g_species);
			rw.startNew();
			clearAnimals(rw);
			uint b2 = placeAnimal(rw, "pb:bear", 3.5);
			tickFine(rw, 6.0f);
			float relaxedHit = 0;
			foreach (var h in rw.takeHits())
				if (h.victim == life.kPlayer && h.attacker == b2) relaxedHit = h.damage;
			CHECK(relaxedHit > 0 && relaxedHit < 18);
		}

		// ---- Venom keeps hurting after the sting ----
		{
			var vw = new SurvivalWorld(g_rules, g_features, info, g_species);
			vw.startNew();
			clearAnimals(vw);
			uint sc = placeAnimal(vw, "pb:giant_scorpion", 3.0);
			vw.setTime(vw.daySeconds() * (vw.day() - 1 + 1.0));  // midnight: scorpions are out
			float poisoned = 0;
			for (int i = 0; i < 200 && poisoned <= 0; ++i) {
				vw.tick(0.05f, new Activity());
				poisoned = vw.player().poison;
			}
			CHECK(poisoned > 0);
			vw.life().remove(sc);
			float h0 = vw.player().needs.health;
			tickFine(vw, 2.0f);
			CHECK(vw.player().needs.health < h0 - 1);
		}

		// ---- Kills are saved with the world ----
		string dir = "build/test_world_life";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var info2 = new WorldInfo();
		double t2 = 0;
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
		var w2 = new SurvivalWorld(g_rules, g_features, info2, g_species);
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("load: %s\n", errors);
		CHECK(w2.life().depletion(life.Ecosystem.regionAt(w.player().spawn.x, w.player().spawn.z + 2.6),
		                          g_species.find("pb:deer"), w2.time(), w2.daySeconds()) == 1);
	}


	static void testTamingInWorld() {
		// Every food an animal can be tamed with exists.
		foreach (var d in g_species.defs())
			foreach (var f in d.tameFoods) CHECK(g_rules.findItem(f) != kNoItem && g_rules.item(g_rules.findItem(f)).isFood);

		var info = new WorldInfo();
		info.gen.seed = 2024;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		clearAnimals(w);
		Player pl = w.player();
		pl.inv.clear();
		CHECK(!w.callPets().ok);
		uint rabbit = placeAnimal(w, "pb:rabbit", 2.4);
		// Nothing in hand, or the wrong food: no feeding (the right mouse button eats it yourself instead).
		CHECK(!w.canFeed(rabbit).ok);
		pl.inv.add(item("pb:raw_meat"), 1);
		pl.hotbar = slotOf(w, item("pb:raw_meat"));
		CHECK(!w.canFeed(rabbit).ok && w.canFeed(rabbit).message.Contains("doesn't eat"));
		pl.inv.add(item("pb:berries"), 5);
		pl.hotbar = slotOf(w, item("pb:berries"));
		CHECK(w.canFeed(rabbit).ok);
		Result r;
		int used = 0;
		do {
			r = w.feed(rabbit);
			++used;
		} while (r.ok && !w.isPet(rabbit) && used < 5);
		CHECK(w.isPet(rabbit));
		CHECK(r.message.Contains("tame"));
		CHECK(pl.inv.count(item("pb:berries")) == 5 - used);
		// You can't strike your own animal.
		Result s = w.canStrike(rabbit, eyeOf(w), aimAt(w, rabbit));
		CHECK(!s.ok && s.message.Contains("your rabbit"));
		CHECK(w.renamePet(rabbit, "Clover").ok);
		CHECK(w.setPetStay(rabbit, true).ok && w.life().find(rabbit).stay);
		CHECK(w.callPets().ok && !w.life().find(rabbit).stay);
		// It follows you about the world.
		tickFine(w, 1.0f);
		CHECK(w.life().find(rabbit) != null);

		// Saved with the world.
		string dir = "build/test_world_pets";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var info2 = new WorldInfo();
		double t2 = 0;
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
		var w2 = new SurvivalWorld(g_rules, g_features, info2, g_species);
		CHECK(w2.load(dir, ref errors));
		int pets = 0;
		foreach (var c in w2.life().creatures())
			if (c.tame) {
				++pets;
				CHECK(c.name == "Clover" && c.species == g_species.find("pb:rabbit"));
			}
		CHECK(pets == 1);
		CHECK(w2.releasePet(w2.life().creatures()[0].id).ok || pets != 1);
		removeAll(dir);

		// Demanding: wild animals are tougher, and there are more enemies.
		WorldInfo di = info;
		di.difficulty = Difficulty.Demanding;
		var dw = new SurvivalWorld(g_rules, g_features, di, g_species);
		dw.startNew();
		tickFine(dw, 0.1f);
		CHECK(dw.life().enemySpawnScale == 2.0f && dw.life().healthScale == 1.5f);
		uint deer = placeAnimal(dw, "pb:deer", 6);
		CHECK(abs(dw.life().find(deer).maxHealth - g_species.def(g_species.find("pb:deer")).health * 1.5f) < 0.01f);
		CHECK(w.life().healthScale == 1.0f);
	}

	static void testWeapons() {
		// Every weapon kind is known to Rules::weapon, and every ranged weapon has something to shoot.
		var ammoKinds = newMap<int>();
		foreach (var d in g_rules.items())
			if (d.isAmmo) { ammoKinds.TryGetValue(d.ammo.kind, out int n); ammoKinds[d.ammo.kind] = n + 1; }
		for (int i = 0; i < g_rules.items().Count; ++i) {
			ItemDef d = g_rules.items()[i];
			if (!d.isTool) continue;
			WeaponStats ws = g_rules.weapon((ItemIndex)i);
			CHECK(ws.ranged || ws.damage > 3);  // better than a bare fist
			if (ws.ranged) {
				if (!ammoKinds.ContainsKey(ws.ammo)) printf("%s shoots %s, which nothing is\n", d.id, ws.ammo);
				CHECK(ammoKinds.ContainsKey(ws.ammo) && ws.draw > 0 && ws.launch > 10);
			}
		}
		// Every weapon and ammo can be made.
		var made = new SortedDictionary<ItemIndex, int>();
		foreach (var pr in g_rules.processes())
			foreach (var o in pr.outputs) { made.TryGetValue(o.item, out int n); made[o.item] = n + 1; }
		foreach (string id in new[] { "pb:wooden_spear", "pb:copper_spear", "pb:wooden_club", "pb:stone_mace", "pb:copper_mace",
		                              "pb:bronze_mace", "pb:copper_sword", "pb:bronze_sword", "pb:bronze_war_axe", "pb:short_bow",
		                              "pb:recurve_bow", "pb:sling", "pb:flint_arrow", "pb:bone_arrow", "pb:bronze_arrow" }) {
			if (!made.ContainsKey(item(id))) printf("nothing makes %s\n", id);
			CHECK(made.ContainsKey(item(id)));
		}
		// Each kind has its own character.
		WeaponStats sword = g_rules.weapon(item("pb:bronze_sword")), mace = g_rules.weapon(item("pb:bronze_mace"));
		WeaponStats spear = g_rules.weapon(item("pb:bronze_spear")), waraxe = g_rules.weapon(item("pb:bronze_war_axe"));
		WeaponStats club = g_rules.weapon(item("pb:wooden_club")), knife = g_rules.weapon(item("pb:bronze_knife"));
		CHECK(sword.sweep > 0 && sword.stagger == 0 && sword.swing < mace.swing);
		CHECK(mace.stagger > club.stagger && club.stagger > 0 && mace.type == life.DamageType.Blunt);
		CHECK(spear.charge > 1 && spear.reach > sword.reach && spear.type == life.DamageType.Pierce);
		CHECK(waraxe.damage > sword.damage && waraxe.damage > mace.damage && waraxe.stamina > sword.stamina);
		CHECK(knife.swing < sword.swing);
		CHECK(g_rules.weapon(item("pb:copper_sword")).damage < sword.damage);
		CHECK(g_rules.weapon(item("pb:stone_mace")).damage < g_rules.weapon(item("pb:copper_mace")).damage);
		WeaponStats bow = g_rules.weapon(item("pb:short_bow")), recurve = g_rules.weapon(item("pb:recurve_bow"));
		CHECK(bow.ranged && bow.ammo == "arrow" && recurve.power > bow.power && recurve.launch > bow.launch);
		CHECK(g_rules.weapon(item("pb:sling")).ammo == "shot" && g_rules.item(item("pb:stone")).isAmmo);
		CHECK(!g_rules.weapon(item("pb:stone_axe")).ranged);

		var info = new WorldInfo();
		info.gen.seed = 2024;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		clearAnimals(w);
		Player pl = w.player();
		pl.inv.clear();
		tickFine(w, 0.1f);

		// ---- The bow ----
		pl.inv.add(item("pb:short_bow"), 1);
		pl.hotbar = slotOf(w, item("pb:short_bow"));
		CHECK(!w.canDraw().ok && w.canDraw().message == "No arrows");
		CHECK(w.ammoSlot() < 0);
		pl.inv.add(item("pb:flint_arrow"), 10);
		pl.inv.add(item("pb:bronze_arrow"), 2);
		CHECK(w.canDraw().ok);
		CHECK(w.ammoSlot() == slotOf(w, item("pb:bronze_arrow")));  // the best arrows first
		// A twitch of the string isn't a shot.
		CHECK(w.drawWeapon(0.05f).ok);
		CHECK(w.drawFraction() > 0 && w.drawFraction() < 0.2f);
		CHECK(!w.loose(eyeOf(w), new DVec3(0, 0, 1)).ok);
		CHECK(pl.inv.count(item("pb:bronze_arrow")) == 2 && pl.draw < 0);
		// Full draw at a deer.
		uint deer = placeAnimal(w, "pb:deer", 9);
		tickFine(w, 0.1f);
		float deerHealth = w.life().find(deer).health;
		for (int i = 0; i < 20; ++i) CHECK(w.drawWeapon(0.05f).ok);
		CHECK(w.drawFraction() == 1.0f);
		CHECK(w.loose(eyeOf(w), aimAt(w, deer)).ok);
		CHECK(pl.inv.count(item("pb:bronze_arrow")) == 1);
		CHECK(w.projectiles().Count == 1 && !w.projectiles()[0].landed);
		tickFine(w, 1.0f);
		CHECK(w.life().find(deer).health < deerHealth);
		CHECK(w.projectiles().Count == 0 || w.projectiles()[0].landed);
		// A full draw hits harder than a half one.
		{
			SurvivalWorld a = new SurvivalWorld(g_rules, g_features, info, g_species), b = new SurvivalWorld(g_rules, g_features, info, g_species);
			foreach (SurvivalWorld x in new[] { a, b }) {
				x.startNew();
				x.player().inv.clear();
				x.player().inv.add(item("pb:short_bow"), 1);
				x.player().inv.add(item("pb:flint_arrow"), 1);
				x.player().hotbar = 0;
			}
			a.drawWeapon(0.8f);
			b.drawWeapon(0.4f);
			a.loose(eyeOf(a), new DVec3(0, 0.2, 1));
			b.loose(eyeOf(b), new DVec3(0, 0.2, 1));
			CHECK(a.projectiles().Count == 1 && b.projectiles().Count == 1);
			if (a.projectiles().Count == 1 && b.projectiles().Count == 1) {
				CHECK(a.projectiles()[0].damage > b.projectiles()[0].damage);
				CHECK(a.projectiles()[0].vel.z > b.projectiles()[0].vel.z);
			}
		}
		// Arrows shot into the ground: some can be picked up again by walking over them.
		w.life().remove(deer);
		w.player().inv.remove(item("pb:bronze_arrow"), pl.inv.count(item("pb:bronze_arrow")));
		for (int i = 0; i < 6; ++i) {
			for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
			CHECK(w.loose(eyeOf(w), new DVec3(0.1 * (i - 3), -0.5, 0.86)).ok);
			tickFine(w, 0.4f);
		}
		CHECK(pl.inv.count(item("pb:flint_arrow")) == 4);
		int whole = 0;
		DVec3 spot = new DVec3();
		foreach (Projectile p in w.projectiles())
			if (p.landed && p.keep) {
				++whole;
				spot = p.pos;
			}
		CHECK(whole >= 1);
		if (whole >= 1) {
			pl.pos = new DVec3(spot.x, pl.pos.y, spot.z - 0.5);
			tickFine(w, 0.2f);
			CHECK(pl.inv.count(item("pb:flint_arrow")) >= 5);
		}
		tickFine(w, 5.0f);
		foreach (Projectile p in w.projectiles()) CHECK(p.landed && p.keep);  // broken ones are gone
		// Put the bow away mid-draw: the draw is dropped.
		w.drawWeapon(0.3f);
		pl.hotbar = (pl.hotbar + 1) % 9;
		tickFine(w, 0.1f);
		CHECK(pl.draw < 0 && w.drawFraction() == 0);

		// ---- A sling stone stuns ----
		pl.inv.clear();
		pl.inv.add(item("pb:sling"), 1);
		pl.inv.add(item("pb:stone"), 5);
		pl.hotbar = 0;
		uint boar = placeAnimal(w, "pb:boar", 6);
		tickFine(w, 0.1f);
		for (int k = 0; k < 12; ++k) w.drawWeapon(0.05f);
		CHECK(w.loose(eyeOf(w), aimAt(w, boar)).ok);
		bool stunned = false;
		for (int k = 0; k < 20 && !stunned; ++k) {
			tickFine(w, 0.05f);
			stunned = w.life().find(boar).stunned > 0;
		}
		CHECK(stunned);
		CHECK(w.life().find(boar).health < w.life().find(boar).maxHealth);
		w.life().remove(boar);

		// ---- Melee ----
		// A mace stuns, and loses the animal the attack it was winding up.
		pl.inv.clear();
		pl.inv.add(item("pb:bronze_mace"), 1);
		pl.hotbar = 0;
		pl.swing = 0;
		uint wolf = placeAnimal(w, "pb:wolf", 2.2);
		w.life().findMut(wolf).windup = 0.1f;
		float stam = pl.needs.stamina;
		CHECK(w.strike(wolf, eyeOf(w), aimAt(w, wolf)).ok);
		CHECK(w.life().find(wolf).stunned > 0 && w.life().find(wolf).windup < 0);
		CHECK(pl.needs.stamina <= stam - mace.stamina + 0.01f);
		// While stunned it doesn't move.
		DVec3 at = w.life().find(wolf).pos;
		tickFine(w, 0.2f);
		CHECK(abs(w.life().find(wolf).pos.x - at.x) < 0.05 && abs(w.life().find(wolf).pos.z - at.z) < 0.05);
		// A bigger animal shakes it off sooner.
		uint bear = placeAnimal(w, "pb:bear", 9);
		w.life().stagger(bear, 1.0f);
		w.life().stagger(wolf, 1.0f);
		CHECK(w.life().find(bear).stunned < w.life().find(wolf).stunned);
		w.life().remove(bear);
		w.life().remove(wolf);

		// A sword sweeps: two animals side by side both take it.
		pl.inv.clear();
		pl.inv.add(item("pb:bronze_sword"), 1);
		pl.hotbar = 0;
		pl.swing = 0;
		pl.needs = new Needs();
		uint d1 = placeAnimal(w, "pb:deer", 2.0);
		uint d2 = placeAnimal(w, "pb:deer", 2.0);
		w.life().findMut(d2).pos.x += 0.9;
		w.life().findMut(d1).pos.x -= 0.4;
		float h2 = w.life().find(d2).health;
		CHECK(w.strike(d1, eyeOf(w), aimAt(w, d1)).ok);
		CHECK(w.life().find(d2).health < h2);
		CHECK(w.life().find(d1).maxHealth - w.life().find(d1).health > h2 - w.life().find(d2).health);  // the swept one takes less
		w.life().remove(d1);
		w.life().remove(d2);
		// An axe doesn't sweep.
		pl.inv.clear();
		pl.inv.add(item("pb:bronze_axe"), 1);
		pl.swing = 0;
		uint e1 = placeAnimal(w, "pb:deer", 2.0);
		uint e2 = placeAnimal(w, "pb:deer", 2.0);
		w.life().findMut(e2).pos.x += 0.9;
		w.life().findMut(e1).pos.x -= 0.4;
		CHECK(w.strike(e1, eyeOf(w), aimAt(w, e1)).ok);
		CHECK(w.life().find(e2).health == w.life().find(e2).maxHealth);
		w.life().remove(e1);
		w.life().remove(e2);

		// A set spear: an animal charging at you takes far more.
		float calm = 0, charge = 0;
		for (int k = 0; k < 2; ++k) {
			pl.inv.clear();
			pl.inv.add(item("pb:bronze_spear"), 1);
			pl.swing = 0;
			uint b = placeAnimal(w, "pb:bear", 3.0);
			life.Creature c = w.life().findMut(b);
			if (k == 1) {
				c.mode = life.Mode.Chase;
				c.target = life.kPlayer;
				c.speed = 6;
			}
			float before = c.health;
			Result r = w.strike(b, eyeOf(w), aimAt(w, b));
			CHECK(r.ok);
			if (k == 0) calm = before - w.life().find(b).health;
			else charge = before - w.life().find(b).health;
			if (k == 1) CHECK(r.message.Contains("ran onto"));
			w.life().remove(b);
		}
		CHECK(charge > calm * 1.4f);
	}

	static void testThrown() {
		// Data: javelins stack and throw themselves; the atlatl throws darts; the slingshot shoots stones.
		WeaponStats jav = g_rules.weapon(item("pb:flint_javelin")), atl = g_rules.weapon(item("pb:atlatl"));
		WeaponStats shot = g_rules.weapon(item("pb:slingshot")), sling = g_rules.weapon(item("pb:sling"));
		CHECK(jav.ranged && jav.ammo == "javelin" && g_rules.item(item("pb:flint_javelin")).isAmmo);
		CHECK(atl.ranged && atl.ammo == "dart" && atl.launch > jav.launch);
		CHECK(shot.ranged && shot.ammo == "shot" && shot.draw < sling.draw);
		CHECK(g_rules.item(item("pb:bronze_javelin")).ammo.damage > g_rules.item(item("pb:flint_javelin")).ammo.damage);
		CHECK(g_rules.item(item("pb:flint_dart")).ammo.damage > g_rules.item(item("pb:flint_arrow")).ammo.damage);
		var made = new SortedDictionary<ItemIndex, int>();
		foreach (var pr in g_rules.processes())
			foreach (var o in pr.outputs) { made.TryGetValue(o.item, out int n); made[o.item] = n + 1; }
		foreach (string id in new[] { "pb:flint_javelin", "pb:bronze_javelin", "pb:atlatl", "pb:flint_dart", "pb:bronze_dart",
		                              "pb:slingshot" }) {
			if (!made.ContainsKey(item(id))) printf("nothing makes %s\n", id);
			CHECK(made.ContainsKey(item(id)));
		}

		var info = new WorldInfo();
		info.gen.seed = 2024;
		info.name = "Thrown";
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		clearAnimals(w);
		Player pl = w.player();
		pl.inv.clear();
		tickFine(w, 0.1f);

		// ---- Javelins stack in one slot and are thrown from the hand ----
		pl.inv.add(item("pb:flint_javelin"), 5);
		pl.hotbar = slotOf(w, item("pb:flint_javelin"));
		CHECK(pl.inv.slots[pl.hotbar].count == 5);
		CHECK(w.ammoSlot() == pl.hotbar && w.canDraw().ok);
		uint bear = placeAnimal(w, "pb:bear", 7);
		w.life().findMut(bear).mode = life.Mode.Sleep;
		w.life().findMut(bear).hold = 1000;
		tickFine(w, 0.1f);
		float bearHealth = w.life().find(bear).health;
		for (int i = 0; i < 4; ++i) {
			for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
			w.life().findMut(bear).health = bearHealth;  // keep it alive to collect them
			CHECK(w.loose(eyeOf(w), aimAt(w, bear)).ok);
			tickFine(w, 0.6f);
		}
		CHECK(pl.inv.count(item("pb:flint_javelin")) == 1);
		CHECK(pl.inv.slots[pl.hotbar].durability > 0);  // throwing doesn't wear what's left
		int stuck = w.lodgedIn(bear);
		CHECK(stuck >= 2 && stuck <= 4);
		// The last one kills it; butchering gets the javelins back.
		w.life().findMut(bear).health = 1;
		for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
		CHECK(w.loose(eyeOf(w), aimAt(w, bear)).ok);
		tickFine(w, 0.6f);
		CHECK(pl.inv.count(item("pb:flint_javelin")) == 0);
		CHECK(!w.life().find(bear).alive());
		int stuckAll = w.lodgedIn(bear);
		CHECK(stuckAll >= stuck);
		pl.inv.add(item("pb:flint_knife"), 1);
		pl.pos.z += 4.5;
		tickFine(w, 0.1f);
		Result b = w.butcher(bear);
		CHECK(b.ok && b.message.Contains("back"));
		CHECK(pl.inv.count(item("pb:flint_javelin")) == stuckAll);
		CHECK(w.lodgedIn(bear) == 0);
		// A javelin's stack keeps together in the pack.
		if (stuckAll > 1) CHECK(pl.inv.slots[slotOf(w, item("pb:flint_javelin"))].count == stuckAll);

		// ---- Atlatl darts, picked up by aiming at them ----
		pl.inv.clear();
		pl.inv.add(item("pb:atlatl"), 1);
		pl.inv.add(item("pb:flint_dart"), 8);
		pl.hotbar = slotOf(w, item("pb:atlatl"));
		CHECK(w.ammoSlot() == slotOf(w, item("pb:flint_dart")));
		uint spent = 0;
		for (int i = 0; i < 8 && spent == 0; ++i) {
			for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
			CHECK(w.loose(eyeOf(w), new DVec3(0.05 * (i - 4), -0.45, 0.89)).ok);
			tickFine(w, 0.5f);
			foreach (Projectile p in w.projectiles())
				if (p.landed && p.keep && g_rules.item(p.ammo).id == "pb:flint_dart") spent = p.id;
		}
		CHECK(spent != 0);
		if (spent != 0) {
			DVec3 at = new DVec3();
			foreach (Projectile p in w.projectiles())
				if (p.id == spent) at = p.pos;
			DVec3 e = eyeOf(w);
			double l = sqrt((at.x - e.x) * (at.x - e.x) + (at.y - e.y) * (at.y - e.y) + (at.z - e.z) * (at.z - e.z));
			double t = 0;
			CHECK(w.raycastProjectile(e, new DVec3((at.x - e.x) / l, (at.y - e.y) / l, (at.z - e.z) / l), 6, ref t) == spent);
			CHECK(w.raycastProjectile(e, new DVec3(0, 1, 0), 6, ref t) == 0);
			int before = pl.inv.count(item("pb:flint_dart"));
			Result r = w.pickUp(spent);
			CHECK(r.ok && r.message.Contains("dart"));
			CHECK(pl.inv.count(item("pb:flint_dart")) == before + 1);
			CHECK(!w.pickUp(spent).ok);
		}

		// ---- Slingshot ----
		pl.inv.clear();
		pl.inv.add(item("pb:slingshot"), 1);
		pl.inv.add(item("pb:stone"), 3);
		pl.hotbar = 0;
		CHECK(w.canDraw().ok);
		for (int k = 0; k < 8; ++k) w.drawWeapon(0.05f);
		CHECK(w.drawFraction() > 0.99f);  // quick to draw
		CHECK(w.loose(eyeOf(w), new DVec3(0, 0.1, 1)).ok);
		CHECK(pl.inv.count(item("pb:stone")) == 2);

		// ---- Spent shots lying about are saved ----
		pl.inv.clear();
		pl.inv.add(item("pb:short_bow"), 1);
		pl.inv.add(item("pb:flint_arrow"), 10);
		pl.hotbar = 0;
		for (int i = 0; i < 10; ++i) {
			for (int k = 0; k < 20; ++k) w.drawWeapon(0.05f);
			w.loose(eyeOf(w), new DVec3(0.1 * (i - 5), -0.5, -0.86));
			tickFine(w, 0.4f);
		}
		int lying = 0;
		foreach (Projectile p in w.projectiles()) lying += (p.landed && p.keep) ? 1 : 0;
		CHECK(lying >= 1);
		string dir = "build/test_thrown";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var w2 = new SurvivalWorld(g_rules, g_features, info, g_species);
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("thrown save: %s\n", errors);
		int lying2 = 0;
		foreach (Projectile p in w2.projectiles()) lying2 += (p.landed && p.keep) ? 1 : 0;
		if (lying2 != lying) printf("lying %d, after load %d of %zu\n", lying, lying2, w2.projectiles().Count);
		CHECK(lying2 == lying);
	}

	static void testGear() {
		// ---- Iron and steel ----
		CHECK(g_rules.findStation("pb:anvil") != survival.kHand);
		ProcessIndex bloom = g_rules.findProcess("smelt_iron"), work = g_rules.findProcess("work_bloom"),
		             steel = g_rules.findProcess("make_steel");
		CHECK(bloom < g_rules.processes().Count && work < g_rules.processes().Count && steel < g_rules.processes().Count);
		if (work < g_rules.processes().Count) {
			CHECK(g_rules.process(bloom).station == g_rules.findStation("pb:furnace"));
			CHECK(g_rules.process(work).station == g_rules.findStation("pb:anvil"));
			CHECK(g_rules.process(work).tools.Count == 1 && g_rules.process(work).tools[0] == "hammer");
		}
		bool ironOre = false;
		foreach (var d in g_features.defs())
			foreach (var dr in d.drops) ironOre |= dr.item == "pb:iron_ore" && d.tier >= 1;
		CHECK(ironOre);
		WeaponStats bs = g_rules.weapon(item("pb:bronze_sword")), @is = g_rules.weapon(item("pb:iron_sword")),
		            ss = g_rules.weapon(item("pb:steel_sword"));
		CHECK(@is.damage > bs.damage && ss.damage > @is.damage);
		CHECK(g_rules.item(item("pb:steel_pick")).tool.durability > g_rules.item(item("pb:iron_pick")).tool.durability);
		CHECK(g_rules.item(item("pb:iron_pick")).tool.durability > g_rules.item(item("pb:bronze_pick")).tool.durability);

		// ---- Every shield and piece of armour can be made, and they get better from hide to steel ----
		var made = new SortedDictionary<ItemIndex, int>();
		foreach (var pr in g_rules.processes())
			foreach (var o in pr.outputs) { made.TryGetValue(o.item, out int n); made[o.item] = n + 1; }
		int shields = 0, bodies = 0, helmets = 0;
		for (int i = 0; i < g_rules.items().Count; ++i) {
			ItemDef d = g_rules.items()[i];
			if (!d.wearable()) continue;
			shields += d.isShield ? 1 : 0;
			bodies += d.isArmor && d.armor.slot == WornSlot.Body ? 1 : 0;
			helmets += d.isArmor && d.armor.slot == WornSlot.Head ? 1 : 0;
			if (!made.ContainsKey((ItemIndex)i)) printf("nothing makes %s\n", d.id);
			CHECK(made.ContainsKey((ItemIndex)i));
			CHECK(d.stack == 1 && d.maxDurability() > 0);
		}
		CHECK(shields == 5 && bodies == 10 && helmets == 6);
		ArmorInfo A(string id) => g_rules.item(item(id)).armor;
		ShieldInfo S(string id) => g_rules.item(item(id)).shield;
		CHECK(S("pb:hide_shield").block < S("pb:copper_shield").block && S("pb:copper_shield").block < S("pb:bronze_shield").block);
		CHECK(S("pb:bronze_shield").block < S("pb:iron_shield").block && S("pb:iron_shield").block < S("pb:steel_shield").block);
		string[] line = { "pb:hide_coat", "pb:leather_armor", "pb:copper_lamellar", "pb:bronze_lamellar", "pb:bronze_scale",
		                  "pb:iron_scale", "pb:steel_plate" };
		for (int i = 1; i < 7; ++i) CHECK(A(line[i]).cut > A(line[i - 1]).cut);
		CHECK(A("pb:iron_mail").cut > A("pb:iron_scale").cut && A("pb:iron_mail").blunt < A("pb:iron_scale").blunt);  // mail
		CHECK(A("pb:iron_plate").weight > A("pb:iron_mail").weight && A("pb:hide_coat").warmth > A("pb:iron_plate").warmth);

		var info = new WorldInfo();
		info.gen.seed = 2024;
		info.gen.generatorVersion = 3;  // animals placed a few metres ahead need open ground: a known start (0.15.0 worlds)
		info.name = "Gear";
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		clearAnimals(w);
		Player pl = w.player();
		pl.inv.clear();
		tickFine(w, 0.1f);

		// ---- Putting it on and taking it off ----
		pl.inv.add(item("pb:steel_plate"), 1);
		pl.inv.add(item("pb:steel_helmet"), 1);
		pl.inv.add(item("pb:hide_coat"), 1);
		pl.inv.add(item("pb:flint_knife"), 1);
		CHECK(!w.putOn(slotOf(w, item("pb:flint_knife"))).ok);
		CHECK(w.protection(life.DamageType.Cut) == 0 && w.load() == 0);
		CHECK(w.putOn(slotOf(w, item("pb:hide_coat"))).ok);
		CHECK(w.worn(WornSlot.Body).item == item("pb:hide_coat") && pl.inv.count(item("pb:hide_coat")) == 0);
		CHECK(w.wornWarmth() > 5);
		CHECK(w.putOn(slotOf(w, item("pb:steel_plate"))).ok);  // swaps: the coat goes back in the pack
		CHECK(w.worn(WornSlot.Body).item == item("pb:steel_plate") && pl.inv.count(item("pb:hide_coat")) == 1);
		CHECK(w.putOn(slotOf(w, item("pb:steel_helmet"))).ok);
		float body = A("pb:steel_plate").cut, head = A("pb:steel_helmet").cut;
		CHECK(abs(w.protection(life.DamageType.Cut) - (1 - (1 - body) * (1 - head))) < 1e-4f);
		CHECK(w.protection(life.DamageType.Claw) == w.protection(life.DamageType.Cut));
		CHECK(w.protection(life.DamageType.Cut) <= SurvivalWorld.kMaxProtection);
		CHECK(w.speedScale() < 0.95f && w.speedScale() >= 0.9f);
		CHECK(w.takeOff(WornSlot.Head).ok && pl.inv.count(item("pb:steel_helmet")) == 1);
		CHECK(!w.takeOff(WornSlot.Head).ok);
		CHECK(w.putOn(slotOf(w, item("pb:steel_helmet"))).ok);

		// ---- Armour takes its share of a bear's claws, and wears ----
		{
			WorldInfo bi = info;
			var bare = new SurvivalWorld(g_rules, g_features, bi, g_species);
			bare.startNew();
			clearAnimals(bare);
			bare.player().inv.clear();
			uint b1 = placeAnimal(bare, "pb:bear", 3.5);
			uint b2 = placeAnimal(w, "pb:bear", 3.5);
			tickFine(bare, 5.0f);
			tickFine(w, 5.0f);
			float rawHit = 0, armHit = 0, armTook = 0;
			double rawKnock = 0, armKnock = 0;
			foreach (var h in bare.takeHits())
				if (h.victim == life.kPlayer && h.attacker == b1) {
					rawHit = h.damage;
					rawKnock = hypot(h.knock.x, h.knock.z);
				}
			foreach (var h in w.takeHits())
				if (h.victim == life.kPlayer && h.attacker == b2) {
					armHit = h.damage;
					armTook = h.armour;
					armKnock = hypot(h.knock.x, h.knock.z);
				}
			CHECK(rawHit > 20 && armHit > 0);
			CHECK(rawKnock > 3 && armKnock > 3);  // a bear's paw shoves you back, armour or not
			CHECK(armHit < rawHit * 0.5f);
			CHECK(abs(armTook / (armHit + armTook) - w.protection(life.DamageType.Claw)) < 0.01f);
			CHECK(w.worn(WornSlot.Body).durability < A("pb:steel_plate").durability);
			CHECK(w.worn(WornSlot.Head).durability < A("pb:steel_helmet").durability);
			w.life().remove(b2);
		}
		pl.needs = new Needs();

		// ---- A raised shield ----
		pl.inv.add(item("pb:bronze_sword"), 1);
		pl.hotbar = slotOf(w, item("pb:bronze_sword"));
		CHECK(!w.canBlock().ok);  // no shield yet
		pl.inv.add(item("pb:steel_shield"), 1);
		CHECK(w.putOn(slotOf(w, item("pb:steel_shield"))).ok);
		CHECK(w.canBlock().ok);
		float walk = w.speedScale();
		w.setBlocking(true, new DVec3(0, 0, 1));  // facing the bear
		CHECK(pl.blocking && w.speedScale() < walk * 0.6f);
		uint b3 = placeAnimal(w, "pb:bear", 3.5);
		CHECK(!w.canStrike(b3, eyeOf(w), aimAt(w, b3)).ok);  // not behind a raised shield
		w.takeHits();
		float blockedHit = -1, rawAgain = 0;
		double blockedKnock = -1;
		bool stunned = false;
		for (int k = 0; k < 120 && blockedHit < 0; ++k) {
			w.setBlocking(true, new DVec3(0, 0, 1));
			tickFine(w, 0.05f);
			foreach (var h in w.takeHits())
				if (h.victim == life.kPlayer && h.attacker == b3) {
					CHECK(h.blocked);
					blockedHit = h.damage;
					blockedKnock = hypot(h.knock.x, h.knock.z);
					rawAgain = h.damage + h.armour;
					stunned = w.life().find(b3).stunned > 0;
				}
		}
		CHECK(blockedHit >= 0 && blockedHit < 3);  // a steel shield and plate: barely a scratch
		CHECK(stunned);                             // shoved back
		CHECK(blockedKnock >= 0 && blockedKnock < 2);  // and you stand your ground
		CHECK(pl.needs.stamina < 100);
		CHECK(w.worn(WornSlot.Shield).durability < S("pb:steel_shield").durability);
		_ = rawAgain;
		// Keep facing it, as a player would: nearly every blow lands on the shield.
		{
			int blocked = 0, all = 0;
			for (int k = 0; k < 300; ++k) {
				DVec3 to = aimAt(w, b3);
				w.setBlocking(true, to);
				pl.needs.stamina = 100;
				pl.needs.health = 100;
				tickFine(w, 0.05f);
				foreach (var h in w.takeHits())
					if (h.victim == life.kPlayer) {
						++all;
						blocked += h.blocked ? 1 : 0;
						if (!h.blocked) {
							life.Creature c = w.life().find(h.attacker);
							printf("unblocked: dir %.2f %.2f, bear at %.2f %.2f, player %.2f %.2f\n", h.dir.x, h.dir.z,
							       c != null ? c.pos.x : 0, c != null ? c.pos.z : 0, pl.pos.x, pl.pos.z);
						}
					}
			}
			CHECK(all >= 3 && blocked == all);
		}
		// From behind, the shield doesn't help.
		w.takeHits();
		bool behind = false;
		for (int k = 0; k < 120 && !behind; ++k) {
			w.setBlocking(true, new DVec3(0, 0, -1));
			pl.needs.stamina = 100;
			tickFine(w, 0.05f);
			foreach (var h in w.takeHits())
				if (h.victim == life.kPlayer && h.attacker == b3) {
					behind = true;
					CHECK(!h.blocked);
				}
		}
		CHECK(behind);
		// Too tired, it drops.
		pl.needs.stamina = 0;
		w.setBlocking(true, new DVec3(0, 0, 1));
		CHECK(!pl.blocking && !w.canBlock().ok);
		w.setBlocking(false, new DVec3(0, 0, 1));
		w.life().remove(b3);
		// No drawing a bow behind it either.
		pl.needs = new Needs();
		pl.inv.add(item("pb:short_bow"), 1);
		pl.inv.add(item("pb:flint_arrow"), 5);
		pl.hotbar = slotOf(w, item("pb:short_bow"));
		w.setBlocking(true, new DVec3(0, 0, 1));
		CHECK(!w.canDraw().ok);
		w.setBlocking(false, new DVec3(0, 0, 1));
		CHECK(w.canDraw().ok);

		// ---- A worn-out shield breaks ----
		pl.worn[(int)WornSlot.Shield].durability = 0.5f;
		uint b4 = placeAnimal(w, "pb:bear", 3.5);
		bool broke = false;
		for (int k = 0; k < 120 && !broke; ++k) {
			w.setBlocking(true, new DVec3(0, 0, 1));
			pl.needs.stamina = 100;
			pl.needs.health = 100;
			tickFine(w, 0.05f);
			broke = w.worn(WornSlot.Shield).empty();
		}
		CHECK(broke && !pl.blocking);
		bool told = false;
		foreach (var n in w.takeNotices()) told |= n.text.Contains("broke");
		CHECK(told);
		w.life().remove(b4);

		// ---- Warm in the cold: armour adds to how warm you feel ----
		{
			var e = new Exposure();
			e.airC = 0;
			float bare = feltTemperature(e);
			e.clothingC = 7;
			CHECK(feltTemperature(e) == bare + 7);
			Needs a = new Needs(), b = new Needs();
			Exposure light = new Exposure(), heavy = new Exposure();
			light.sprinting = heavy.sprinting = true;
			heavy.load = 15;
			updateNeeds(ref a, Difficulty.Normal, light, 1.0f);
			updateNeeds(ref b, Difficulty.Normal, heavy, 1.0f);
			CHECK(b.stamina < a.stamina);  // heavy armour tires you sooner
		}

		// ---- What you wear is saved ----
		pl.inv.add(item("pb:copper_shield"), 1);
		CHECK(w.putOn(slotOf(w, item("pb:copper_shield"))).ok);
		float bodyLeft = w.worn(WornSlot.Body).durability;
		string dir = "build/test_gear";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var w2 = new SurvivalWorld(g_rules, g_features, info, g_species);
		CHECK(w2.load(dir, ref errors));
		CHECK(w2.worn(WornSlot.Body).item == item("pb:steel_plate"));
		CHECK(abs(w2.worn(WornSlot.Body).durability - bodyLeft) < 0.01f);
		CHECK(w2.worn(WornSlot.Head).item == item("pb:steel_helmet"));
		CHECK(w2.worn(WornSlot.Shield).item == item("pb:copper_shield"));
	}

	static void testSafeSpawn() {
		var info = new WorldInfo();
		info.gen.seed = 7;  // savannah: lions about
		info.gen.generatorVersion = 3;  // a known start with lions about (0.15.0 worlds)
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		CHECK(w.safeRadius == SurvivalWorld.kSafeRadius);
		// Walk round the spawn so the regions round it fill: no enemy starts inside the safe area.
		DVec3 spawn = w.player().spawn;
		for (int i = 0; i < 8; ++i) {
			double a = i * 0.785;
			w.player().pos = new DVec3(spawn.x + sin(a) * 40, spawn.y, spawn.z + cos(a) * 40);
			tickFine(w, 0.5f);
		}
		w.player().pos = spawn;
		tickFine(w, 1.0f);
		int enemies = 0;
		foreach (var cr in w.life().creatures()) {
			if (!g_species.def(cr.species).enemy()) continue;
			++enemies;
			CHECK(hypot(cr.pos.x - spawn.x, cr.pos.z - spawn.z) >= SurvivalWorld.kSafeRadius - 1);
		}
		printf("  safe spawn: %d enemies about, none inside\n", enemies);

		// A lion that finds itself inside walks out, and doesn't touch you on the way.
		w.life().autoSpawn = false;
		{
			var ids = new List<uint>();
			foreach (var cr in w.life().creatures()) ids.Add(cr.id);
			foreach (var id in ids) w.life().remove(id);
		}
		Player pl = w.player();
		pl.needs = new Needs();
		uint lion = placeAnimal(w, "pb:lion", 4);
		w.takeHits();
		tickFine(w, 50.0f);
		CHECK(pl.needs.health >= 99);
		life.Creature c = w.life().find(lion);
		if (c != null) printf("  lion at %.1f m, mode %s\n", hypot(c.pos.x - spawn.x, c.pos.z - spawn.z), life.modeName(c.mode));
		CHECK(c != null && hypot(c.pos.x - spawn.x, c.pos.z - spawn.z) > SurvivalWorld.kSafeRadius - 2);
		// Step out to it and it's a lion again.
		if (c != null) {
			double dx = c.pos.x - spawn.x, dz = c.pos.z - spawn.z, l = hypot(dx, dz);
			double x = c.pos.x + dx / l * 3, z = c.pos.z + dz / l * 3;  // just beyond it, outside the safe area
			pl.pos = new DVec3(x, w.terrain().surfaceY((long)floor(x / world.kCellM), (long)floor(z / world.kCellM)) * kPlateM, z);
			tickFine(w, 15.0f);
			CHECK(pl.needs.health < 95 || pl.dead);
		}
	}

	// The calendar, the sun through the year, the moon, and the season length a world keeps.
	static void testSkyAndCalendar() {
		const double ds = 1200;  // a 20-minute day
		Calendar calAt(double day, int seasonDays = 12) => calendarAt(day * ds, ds, seasonDays);
		{
			Calendar c = calAt(0.3);
			CHECK(c.day == 1 && c.year == 1 && c.season == Season.Spring && c.dayOfSeason == 1 && c.seasonDays == 12);
		}
		CHECK(calAt(11.9).season == Season.Spring && calAt(11.9).dayOfSeason == 12);
		CHECK(calAt(12).season == Season.Summer && calAt(12).dayOfSeason == 1);
		CHECK(calAt(36.5).season == Season.Winter);
		CHECK(calAt(47.99).season == Season.Winter && calAt(47.99).dayOfSeason == 12 && calAt(47.99).year == 1);
		CHECK(calAt(48).season == Season.Spring && calAt(48).year == 2 && calAt(48).day == 49);
		CHECK(calAt(6, 6).season == Season.Summer && calAt(30, 6).year == 2);
		CHECK(calAt(30, 24).season == Season.Summer && calAt(30, 24).dayOfSeason == 7);
		CHECK(clampSeasonDays(0) == 3 && clampSeasonDays(500) == 96 && clampSeasonDays(12) == 12);
		CHECK(seasonName(Season.Autumn) == "Autumn");

		// Long summer days, short winter ones; even at the equinoxes.
		double spring = daylightHours(0), summer = daylightHours(0.25), autumn = daylightHours(0.5), winter = daylightHours(0.75);
		printf("  daylight: spring %.1f h, summer %.1f h, autumn %.1f h, winter %.1f h\n", spring, summer, autumn, winter);
		CHECK(abs(spring - 12) < 0.05 && abs(autumn - 12) < 0.05);
		CHECK(summer > 14.5 && summer < 15.2);
		CHECK(winter > 8.8 && winter < 9.5);
		CHECK(noonSunHeight(0.25) > noonSunHeight(0) && noonSunHeight(0) > noonSunHeight(0.75));

		DVec3 sunAt(double day) => skyAt(day * ds, ds, 12).sun;
		// Noon: due south, as high as the day allows.
		foreach (double d in new[] { 0.0, 12.0, 36.0 }) {
			DVec3 s = sunAt(d + 0.5);
			CHECK(abs(s.x) < 0.01 && s.z > 0);
			CHECK(abs(s.y - noonSunHeight((d + 0.5) / 48)) < 0.01);
		}
		// Six in the morning: rising in the east at the equinox, well up in summer, still down in winter.
		CHECK(abs(sunAt(0.25).y) < 0.03 && sunAt(0.25).x > 0.95);
		CHECK(sunAt(12.25).y > 0.1);
		CHECK(sunAt(36.25).y < -0.1);
		// Midnight: below the horizon.
		CHECK(sunAt(5).y < -0.4);

		// The moon starts full, rises as the sun sets, and is new half a cycle later; a winter full moon rides higher
		// than a summer one.
		SkyState full = skyAt(0, ds, 12);
		CHECK(abs(full.moonPhase - 0.5f) < 1e-4f && full.moonLit > 0.99f && full.moon.y > 0.3);
		CHECK(moonPhaseName(full.moonPhase) == "Full moon");
		SkyState newMoon = skyAt(4 * ds, ds, 12);
		CHECK(newMoon.moonLit < 0.01f && moonPhaseName(newMoon.moonPhase) == "New moon");
		CHECK(skyAt(40 * ds, ds, 12).moon.y > skyAt(16 * ds, ds, 12).moon.y + 0.3);
		// The stars turn: the same hour a season apart shows a different sky.
		SkyState a = skyAt(0.0 * ds, ds, 12), b = skyAt(12.0 * ds, ds, 12);
		CHECK(abs(a.ex.x - b.ex.x) + abs(a.ex.z - b.ex.z) > 0.5);

		// A world: 20-minute days by default, starts on day 1 of spring, and keeps its season length.
		var info = new WorldInfo();
		CHECK(info.dayMinutes == 20 && info.seasonDays == 12);
		info.seasonDays = 6;
		info.gen.seed = 11;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		CHECK(w.calendar().day == 1 && w.calendar().season == Season.Spring && w.calendar().seasonDays == 6);
		w.setTime((6 + 0.5) * w.daySeconds());
		CHECK(w.calendar().season == Season.Summer);
		CHECK(abs(w.sunHeight() - (float)noonSunHeight(6.5 / 24)) < 0.01f);
		CHECK(w.clock().daylight() && abs(w.clock().sunNoon - w.noonSunHeight()) < 1e-5f);
		// Summer noon is warmer than spring noon, and midnight colder than either.
		DVec3 here = w.player().pos;
		float summerNoon = w.airTemperature(here);
		w.setTime(0.5 * w.daySeconds());
		float springNoon = w.airTemperature(here);
		w.setTime(1.0 * w.daySeconds());
		float springNight = w.airTemperature(here);
		CHECK(summerNoon > springNoon && springNoon > springNight + 8);
		CHECK(!w.clock().daylight());
		string dir = "build/test_world_sky";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var back = new WorldInfo();
		double t = 0;
		CHECK(SurvivalWorld.readInfo(dir, ref back, ref t, ref errors));
		CHECK(back.seasonDays == 6 && back.dayMinutes == 20);
	}

	// The seasons in a world: warmer summers, colder winters, leaves that turn and fall, berries only in season.
	static void testSeasons() {
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 3;  // a known start with bushes and trees near (0.15.0 worlds)
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		double ds = w.daySeconds();
		// A temperate spot with a berry bush and a broadleaf tree.
		world.Feature bush = new world.Feature(), tree = new world.Feature();
		bool haveBush = false, haveTree = false;
		long half = (long)(info.gen.sizeKm * 500 / world.kCellM);
		var fs = new List<world.Feature>();
		for (long z = -half / 2; z < half / 2 && !(haveBush && haveTree); z += 211)
			for (long x = -half / 2; x < half / 2 && !(haveBush && haveTree); x += 173) {
				world.Column c = w.terrain().column(x, z);
				if (c.biome != world.Biome.TemperateForest || c.temperature > 13) continue;
				fs.Clear();
				w.standingFeatures(floorDiv(x, world.kChunkCells), floorDiv(z, world.kChunkCells), fs);
				foreach (world.Feature f in fs) {
					string id = g_features.def(f.def).id;
					if (id == "berry_bush" && !haveBush) { bush = f; haveBush = true; }
					if (id == "tree_broadleaf" && !haveTree) { tree = f; haveTree = true; }
				}
			}
		CHECK(haveBush && haveTree);
		if (!haveBush || !haveTree) return;
		var spot = new DVec3(tree.x, tree.y, tree.z);
		void at(double day) => w.setTime(day * ds);
		at(15.5);  // midsummer noon (12-day seasons)
		float summer = w.airTemperature(spot);
		world.Feature t = tree;
		w.seasonLook(ref t);
		CHECK(t.leaves == world.LeafStage.Green && t.inSeason == world.kSummerBit);
		at(39.5);  // midwinter noon
		float winter = w.airTemperature(spot);
		w.seasonLook(ref t);
		printf("  temperate: %.1f C at midsummer noon, %.1f C at midwinter noon; winter leaves %d\n", summer, winter,
		       (int)t.leaves);
		CHECK(summer - winter > 15);
		CHECK(t.leaves == world.LeafStage.Bare && t.inSeason == world.kWinterBit);
		at(30.5);  // autumn
		w.seasonLook(ref t);
		CHECK(t.leaves != world.LeafStage.Green && t.leaves != world.LeafStage.Budding);
		// The loaded list carries today's look too.
		fs.Clear();
		w.standingFeatures(floorDiv((long)floor(tree.x / world.kCellM), world.kChunkCells),
		                   floorDiv((long)floor(tree.z / world.kCellM), world.kChunkCells), fs);
		foreach (world.Feature f in fs)
			if (f.id == tree.id) CHECK(f.leaves == t.leaves && f.inSeason == world.kAutumnBit);
		// No berries in winter; berries in summer.
		ItemIndex berries = g_rules.findItem("pb:berries");
		int pick(double day) {
			at(day);
			w.player().pos = new DVec3(bush.x + 0.8, bush.y, bush.z);
			int before = w.player().inv.count(berries);
			Result r = w.harvest(bush.id);
			CHECK(r.ok);
			return w.player().inv.count(berries) - before;
		}
		CHECK(pick(40.5) == 0);
		CHECK(pick(50 + 16.5) >= 2);  // the next summer, long after it grew back
	}


	// Food spoilage: freshness by temperature, stages, rot, food poisoning, containers and cellars, saving.
	static void testSpoilage() {
		// The arithmetic.
		CHECK(abs(spoilRate(20) - 1) < 1e-5f && abs(spoilRate(30) - 2) < 1e-5f && abs(spoilRate(10) - 0.5f) < 1e-5f);
		CHECK(abs(spoilRate(-5) - 0.25f / 20) < 1e-6f);
		CHECK(freshStage(0.6f) == FreshStage.Fresh && freshStage(0.3f) == FreshStage.Stale &&
		      freshStage(0.1f) == FreshStage.Spoiled && freshStage(0) == FreshStage.Rotten);
		ItemIndex meat = item("pb:raw_meat"), cooked = item("pb:cooked_meat"), berries = item("pb:berries");
		ItemIndex nuts = item("pb:nuts"), rot = item("pb:rot"), stone = item("pb:stone");
		ItemDef md = g_rules.item(meat);
		CHECK(md.perishable() && md.shelf == 1.5f && md.rotsTo == rot);
		CHECK(!g_rules.item(rot).perishable() && !g_rules.item(stone).perishable());
		CHECK(g_rules.item(nuts).dry && g_rules.item(cooked).cooked);
		CHECK(abs(freshLoss(md, new Keeping(20, 1, 1), 1.5) - 1) < 1e-5f);
		CHECK(abs(freshLoss(md, new Keeping(30, 1, 1), 0.75) - 1) < 1e-5f);    // twice as fast 10 C warmer
		CHECK(abs(freshLoss(md, new Keeping(20, 0.5f, 1), 1.5) - 0.5f) < 1e-5f);  // Slow
		CHECK(freshLoss(md, new Keeping(20, 0, 1), 100) == 0);                     // Off
		CHECK(abs(daysUntil(g_rules.item(nuts), 1, 0, new Keeping(20, 1, 2)) - 300) < 1e-3);  // a jar doubles dry food's life
		CHECK(abs(daysUntil(md, 1, 0, new Keeping(20, 1, 2)) - 1.5) < 1e-3);                    // but not meat's
		CHECK(!isfinite(daysUntil(g_rules.item(stone), 1, 0, new Keeping(20, 1, 1))));
		CHECK(defaultSpoilage(Difficulty.Relaxed) == Spoilage.Slow && defaultSpoilage(Difficulty.Normal) == Spoilage.Normal);

		// Stacks merge by count; rotten food turns into rot, count for count.
		var inv = new Inventory(g_rules);
		inv.add(meat, 2, -1, 1.0f);
		inv.add(meat, 2, -1, 0.5f);
		CHECK(inv.slots[0].count == 4 && abs(inv.slots[0].fresh - 0.75f) < 1e-5f);
		float took = 0;
		inv.remove(meat, 1, ref took);
		CHECK(abs(took - 0.75f) < 1e-5f);
		inv.slots[1] = new ItemStack(meat, 5, 0, 0.1f);
		inv.slots[2] = new ItemStack(stone, 5, 0, 1);
		CHECK(spoilStacks(inv.slots, g_rules, new Keeping(20, 1, 1), 0.5) == 1);
		CHECK(inv.slots[1].item == rot && inv.slots[1].count == 5 && inv.slots[2].item == stone);
		CHECK(inv.slots[0].item == meat && abs(inv.slots[0].fresh - (0.75f - 1.0f / 3)) < 1e-4f);

		var info = new WorldInfo();
		info.gen.seed = 2024;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		Player pl = w.player();
		pl.inv.clear();

		// In the pack, food spoils at the air temperature.
		pl.inv.slots[0] = new ItemStack(meat, 3, 0, 1);
		float air = w.airTemperature(pl.pos);
		runFor(w, 60);
		float expect = 1 - freshLoss(md, new Keeping(air, 1, 1), 60 / w.daySeconds());
		printf("  raw meat in the pack at %.1f C: %.3f after a minute (expected about %.3f)\n", air, pl.inv.slots[0].fresh, expect);
		CHECK(abs(pl.inv.slots[0].fresh - expect) < 0.01f);

		// Eating: stale food is worth less; spoiled food may make you ill.
		pl.needs.hunger = 30;
		pl.inv.slots[1] = new ItemStack(berries, 3, 0, 0.3f);
		float h0 = pl.needs.hunger;
		Result r = w.consume(1);
		CHECK(r.ok && r.message.Contains("stale"));
		CHECK(abs(pl.needs.hunger - h0 - 6 * 0.7f) < 0.05f);
		pl.inv.slots[2] = new ItemStack(meat, 10, 0, 0.1f);
		int meals = 0;
		while (pl.sick <= 0 && meals < 10) {
			pl.needs.hunger = 20;
			pl.needs.health = 100;
			r = w.consume(2);
			++meals;
		}
		printf("  food poisoning after %d spoiled meals: %.0f s\n", meals, pl.sick);
		CHECK(pl.sick >= kSickMinSeconds && pl.sick <= kSickMaxSeconds);
		CHECK(r.message.Contains("food poisoning"));
		{
			// Sick, hunger drains twice as fast.
			Needs a = new Needs(), b = new Needs();
			var e = new Exposure();
			updateNeeds(ref a, Difficulty.Normal, e, 30);
			e.sick = true;
			updateNeeds(ref b, Difficulty.Normal, e, 30);
			CHECK(abs((100 - b.hunger) - 2 * (100 - a.hunger)) < 1e-3f);
		}
		w.takeNotices();
		runFor(w, kSickMaxSeconds + 5);
		CHECK(pl.sick == 0);
		bool retched = false, better = false;
		foreach (life.Notice n in w.takeNotices()) {
			retched |= n.text.Contains("lost some of what you ate");
			better |= n.text.Contains("feel better");
		}
		CHECK(retched && better);

		// Cooking keeps freshness: half-fresh raw meat roasts into half-fresh cooked meat.
		pl.inv.clear();
		pl.needs = new Needs();
		pl.inv.add(item("pb:campfire"), 1);
		uint fire = placeNearby(w, 0);
		CHECK(fire != 0);
		pl.inv.add(item("pb:log"), 4);
		CHECK(w.addFuel(fire, 0, 4).ok && w.setLit(fire, true).ok);
		pl.inv.add(meat, 1, -1, 0.5f);
		CHECK(w.queue(fire, proc("roast_meat"), 1).ok);
		runFor(w, 12);
		CHECK(w.takeOutput(fire).ok);
		CHECK(pl.inv.count(cooked) == 1);
		foreach (ItemStack st in pl.inv.slots)
			if (st.item == cooked) {
				printf("  roasted half-fresh meat: cooked meat %.3f fresh\n", st.fresh);
				CHECK(st.fresh < 0.5f && st.fresh > 0.48f);
			}

		// A crate on the ground: things go in and out, and it keeps food at the air temperature.
		pl.inv.clear();
		pl.inv.add(item("pb:crate"), 1);
		uint crate = placeNearby(w, 0);
		CHECK(crate != 0);
		Station cs = w.station(crate);
		CHECK(cs != null && cs.items.Length == 9 && w.contents(crate) != null && w.contents(fire) == null);
		CHECK(w.burial(cs) == 0 && w.underSky(cs));
		// Out in the open, the sun warms it by day.
		float sunNow = max(0.0f, w.sunHeight());
		CHECK(abs(w.storageTemperature(cs) - w.airTemperature(w.stationCenter(cs)) - SurvivalWorld.kSunWarmC * sunNow) < 1e-3f);
		pl.inv.add(meat, 4, -1, 1.0f);
		pl.inv.add(stone, 10);
		pl.inv.add(item("pb:flint_knife"), 1);
		CHECK(w.storeAll(crate, true).ok);                   // food only
		CHECK(pl.inv.count(meat) == 0 && pl.inv.count(stone) == 10);
		CHECK(w.contents(crate)[0].item == meat && w.contents(crate)[0].count == 4);
		pl.inv.add(meat, 4, -1, 0.5f);
		int slot = -1;
		for (int i = 0; i < Inventory.kSlots; ++i)
			if (pl.inv.slots[i].item == meat) slot = i;
		CHECK(w.store(crate, slot, 2).ok);                   // two of them; they merge with the fresh ones
		CHECK(pl.inv.count(meat) == 2 && w.contents(crate)[0].count == 6);
		CHECK(abs(w.contents(crate)[0].fresh - (4 * 1.0f + 2 * 0.5f) / 6) < 0.01f);
		CHECK(!w.pickUpStation(crate).ok);                   // not while it's full
		CHECK(w.retrieve(crate, 0, 1).ok && pl.inv.count(meat) == 3);
		CHECK(w.takeAll(crate).ok && pl.inv.count(meat) == 8);
		CHECK(w.storeAll(crate, false).ok);                  // everything below the hotbar, and food from anywhere
		for (int i = 0; i < Inventory.kSlots; ++i) {
			ItemStack st = pl.inv.slots[i];
			CHECK(st.empty() || (i < Inventory.kHotbar && !g_rules.item(st.item).perishable()));
		}
		CHECK(w.takeAll(crate).ok);

		// A cellar: dig a pit, put a crate at the bottom, and heap earth over it.
		pl.inv.clear();
		long px = (long)floor(pl.pos.x / world.kCellM);
		long pz = (long)floor(pl.pos.z / world.kCellM);
		uint cellar = 0;
		long x0 = 0, z0 = 0, floorY = 0;
		for (int attempt = 0; attempt < 12 && cellar == 0; ++attempt) {
			x0 = px + 3 + attempt * 9;
			z0 = pz - 2;
			long top = 1 << 30;
			for (long x = x0; x < x0 + 6; ++x)
				for (long z = z0; z < z0 + 5; ++z) top = min(top, w.terrain().surfaceY(x, z));
			floorY = top - 20;
			for (long x = x0; x < x0 + 6; ++x)
				for (long z = z0; z < z0 + 5; ++z)
					for (long y = floorY; y < w.terrain().surfaceY(x, z) + 1; ++y) w.terrain().setCell(x, y, z, world.Mat.Air);
			pl.pos = new DVec3((x0 - 1.5) * world.kCellM, (double)w.terrain().surfaceY(x0 - 2, z0 + 2) * kPlateM, (z0 + 2.5) * world.kCellM);
			pl.inv.add(item("pb:crate"), 1);
			if (w.placeStation(0, new CellPos(x0 + 1, floorY, z0 + 1), 0).ok) cellar = back(w.stations()).id;
			else pl.inv.clear();
		}
		CHECK(cellar != 0);
		if (cellar == 0) return;
		Station cellarSt = w.station(cellar);
		float open = w.burial(cellarSt);
		// Earth over it: fill the pit's top 10 plates (1.2 m).
		long rim = w.terrain().column(x0 + 3, z0 + 2).height;
		for (long x = x0; x < x0 + 6; ++x)
			for (long z = z0; z < z0 + 5; ++z)
				for (long y = rim - 10; y < rim; ++y) w.terrain().setCell(x, y, z, world.Mat.Dirt);
		float covered = w.burial(cellarSt);
		DVec3 cc = w.stationCenter(cellarSt);
		printf("  cellar: buried %.2f open, %.2f covered; %.1f C inside, air %.1f C, ground %.1f C\n", open, covered,
		       w.storageTemperature(cellarSt), w.airTemperature(cc), w.groundTemperature(cc));
		CHECK(abs(open - 0.5f) < 1e-4f && abs(covered - 1) < 1e-4f && !w.underSky(cellarSt));
		CHECK(abs(w.storageTemperature(cellarSt) - w.groundTemperature(cc)) < 1e-3f);

		// The cellar keeps food longer than a crate out in the summer sun. Containers catch up after a long gap.
		pl.pos = w.stationCenter(w.station(crate));
		pl.inv.add(berries, 10);
		CHECK(w.storeAll(crate, true).ok);
		pl.pos = cc;
		pl.inv.add(berries, 10);
		CHECK(w.storeAll(cellar, true).ok);
		pl.inv.add(meat, 5);
		CHECK(w.storeAll(cellar, true).ok);
		w.setTime(w.time() + 1.5 * w.daySeconds());
		w.catchUp(crate);
		w.catchUp(cellar);
		ItemStack outside = w.contents(crate)[0], inside = w.contents(cellar)[0];
		printf("  berries after a day and a half: %.2f in the crate, %.2f in the cellar\n", outside.fresh, inside.fresh);
		CHECK(outside.item == berries && inside.item == berries);
		CHECK(inside.fresh > outside.fresh);
		CHECK(w.contents(cellar)[1].item == meat || w.contents(cellar)[1].item == rot);
		w.setTime(w.time() + 3 * w.daySeconds());
		w.catchUp(cellar);
		CHECK(w.contents(cellar)[1].item == rot && w.contents(cellar)[1].count == 5);

		// Saving keeps freshness, the containers, food poisoning and the setting.
		pl.inv.add(berries, 3, -1, 0.42f);
		w.catchUp(crate);
		pl.sick = 100;
		string dir = "build/test_spoilage";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var info2 = new WorldInfo();
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref errors));
		CHECK(info2.spoilage == Spoilage.Normal);
		var w2 = new SurvivalWorld(g_rules, g_features, info2);
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("load: %s\n", errors);
		CHECK(abs(w2.player().sick - 100) < 1e-3f);
		CHECK(w2.player().inv.count(berries) == 3 && abs(w2.player().inv.slots[0].fresh - 0.42f) < 1e-4f);
		CHECK(w2.contents(crate) != null && w2.contents(cellar) != null);
		foreach (uint id in new[] { crate, cellar })
			for (int i = 0; i < w.contents(id).Length; ++i) {
				ItemStack x = w.contents(id)[i], y = w2.contents(id)[i];
				CHECK(x.item == y.item && x.count == y.count && abs(x.fresh - y.fresh) < 1e-4f);
			}
		CHECK(w2.contents(cellar)[1].item == rot && abs(w2.station(cellar).updated - w.station(cellar).updated) < 1e-6);
		// A world from before 0.13.0 (no setting saved) gets its difficulty's default.
		{
			string path = dir + "/world.json";
			string text = File.Exists(path) ? File.ReadAllText(path) : "";
			int at = text.IndexOf("\"spoilage\"", StringComparison.Ordinal);
			CHECK(at != -1);
			text = text.Remove(at, text.IndexOf(',', at) - at + 1);
			int d = text.IndexOf("\"normal\"", StringComparison.Ordinal);
			if (d != -1) text = text.Substring(0, d) + "\"relaxed\"" + text.Substring(d + 8);
			File.WriteAllText(path, text);
			var old = new WorldInfo();
			CHECK(SurvivalWorld.readInfo(dir, ref old, ref errors));
			CHECK(old.difficulty == Difficulty.Relaxed && old.spoilage == Spoilage.Slow);
		}
		// Off: nothing spoils.
		var offInfo = new WorldInfo();
		offInfo.spoilage = Spoilage.Off;
		var off = new SurvivalWorld(g_rules, g_features, offInfo);
		off.startNew();
		off.player().inv.clear();
		off.player().inv.add(meat, 2);
		runFor(off, 30);
		CHECK(off.player().inv.slots[0].fresh == 1);
	}

	// Frozen water, ice and snow, iceboxes, drying racks and salt (0.14).
	static void testIceAndPreserving() {
		// ---- Melting arithmetic.
		ItemIndex ice = item("pb:ice"), snow = item("pb:snow"), meat = item("pb:raw_meat");
		ItemDef iceD = g_rules.item(ice);
		CHECK(iceD.melts() && iceD.melt == 10 && !iceD.perishable() && iceD.wastes() && g_rules.item(snow).melts());
		var warm = new Keeping(10, 1, 1);
		CHECK(abs(meltLoss(iceD, warm, 1, 1) - 1.0f) < 1e-5f);         // a lone piece lasts a day at 10 C
		CHECK(abs(meltLoss(iceD, warm, 1, 8) - 0.5f) < 1e-5f);         // eight together last twice as long
		CHECK(meltLoss(iceD, new Keeping(-3, 1, 1), 5, 1) == 0);       // frozen: no melting
		CHECK(meltLoss(iceD, new Keeping(20, 0, 1), 1, 1) == 0);       // spoilage off: nor melting
		{
			ItemStack[] pack = arrayOf(3, () => new ItemStack());
			pack[0] = new ItemStack(ice, 1, -1, 1);
			int melted = 0;
			spoilStacks(pack, g_rules, new Keeping(20, 1, 1), 0.6, ref melted);
			CHECK(pack[0].empty() && melted == 1);
		}
		{
			// An icebox at 30 C: the meat keeps at 2 C while the ice lasts; the ice melts six times slower than in the open.
			ItemStack[] box = arrayOf(4, () => new ItemStack()), crate = arrayOf(4, () => new ItemStack());
			box[0] = new ItemStack(meat, 2, -1, 1);
			box[1] = new ItemStack(ice, 4, -1, 1);
			crate[0] = new ItemStack(meat, 2, -1, 1);
			var k = new Keeping(30, 1, 1, 6);
			spoilStacks(box, g_rules, k, 0.5);
			spoilStacks(crate, g_rules, new Keeping(30, 1, 1), 0.5);
			float iceLeft = 1 - 0.5f * 30 / (10 * 6 * cbrt(4.0f));
			printf("  icebox at 30 C for half a day: meat %.3f (crate %.3f), ice %.3f\n", box[0].fresh, crate[0].fresh, box[1].fresh);
			CHECK(abs(box[0].fresh - (1 - spoilRate(kIceboxC) / 1.5f * 0.5f)) < 1e-4f);
			CHECK(abs(crate[0].fresh - (1 - spoilRate(30) / 1.5f * 0.5f)) < 1e-4f);
			CHECK(abs(box[1].fresh - iceLeft) < 1e-4f);
			Keeping iced = k;
			iced.iced = true;
			CHECK(iced.foodC() == kIceboxC && k.foodC() == 30);
			CHECK(freshLabel(iceD, 1, new Keeping(20, 1, 1)).Contains("Melting: gone in 0.5 days"));
			CHECK(freshLabel(iceD, 1, new Keeping(-4, 1, 1)).Contains("Frozen solid"));
		}
		CHECK(g_rules.station(g_rules.findStation("pb:icebox")).insulation == 6);
		CHECK(g_rules.station(g_rules.findStation("pb:drying_rack")).sun);
		CHECK(proc("pound_pemmican") < g_rules.processes().Count && proc("melt_snow") < g_rules.processes().Count && proc("boil_salt") < g_rules.processes().Count);

		// ---- Frozen water.
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;  // a finite world: its spawn is always somewhere mild, for the warm half below
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		Player pl = w.player();
		double ds = w.daySeconds();
		w.setTime(15.5 * ds);
		double summer = w.snowYear();
		w.setTime(39.5 * ds);  // midwinter noon
		double winter = w.snowYear();
		CHECK(w.terrain().iceYear() == winter);
		// Water that freezes in winter and not in summer, with frozen water all round it.
		long half = (long)(info.gen.sizeKm * 500 / world.kCellM);
		long px = 0, pz = 0;
		bool found = false;
		for (long z = -half; z < half && !found; z += 37)
			for (long x = -half; x < half && !found; x += 41) {
				world.Column c = w.terrain().column(x, z);
				if (c.height > -3 || !world.frozenOver(c, winter) || world.frozenOver(c, summer)) continue;
				bool all = true;
				for (long dx = -4; dx <= 4 && all; ++dx)
					for (long dz = -4; dz <= 4 && all; ++dz) {
						world.Column n = w.terrain().column(x + dx, z + dz);
						all = n.height <= -2 && world.frozenOver(n, winter);
					}
				if (all) { px = x; pz = z; found = true; }
			}
		CHECK(found);
		if (!found) return;
		world.Terrain t = w.terrain();
		CHECK(t.cell(px, world.kIceY, pz) == world.Mat.Ice && t.frozenOver(px, pz));
		CHECK(t.surfaceY(px, pz) == 0 && !t.water(px, world.kIceY, pz) && t.water(px, world.kIceY - 1, pz));
		CHECK(!t.openWater(px, world.kIceY - 1, pz));
		// Standing on the ice, you can't drink through it.
		pl.pos = new DVec3((px + 0.5) * world.kCellM, 0, (pz + 0.5) * world.kCellM);
		pl.needs.thirst = 50;
		Result r = w.drinkWater();
		CHECK(!r.ok && r.message.Contains("frozen"));
		// It needs a pick or an axe.
		var hole = new CellPos(px + 1, world.kIceY, pz);
		r = w.canDig(hole);
		CHECK(!r.ok && r.message.Contains("pick or an axe"));
		pl.inv.add(item("pb:stone_axe"), 1);
		r = w.dig(hole);
		CHECK(r.ok && pl.inv.count(ice) == 1);
		printf("  cut a hole in the ice at (%lld, %lld): %s\n", (long)hole.x, (long)hole.z, r.message);
		CHECK(t.cell(hole.x, hole.y, hole.z) == world.Mat.Air && t.openWater(hole.x, hole.y, hole.z));
		CHECK(t.surfaceY(hole.x, hole.z) == t.column(hole.x, hole.z).height);
		CHECK(w.drinkWater().ok && pl.needs.thirst > 50);
		pl.inv.add(item("pb:fired_pot"), 1);
		CHECK(w.fillPot(slotOf(w, item("pb:fired_pot"))).ok && pl.inv.count(item("pb:pot_of_water")) == 1);
		// The mesher draws the ice in winter, and not in summer.
		{
			long cx = floorDiv(px, world.kChunkCells), cz = floorDiv(pz, world.kChunkCells);
			world.EditSnapshot snap = world.snapshotEdits(t, cx, cz);
			int iceTops(double yf) {
				var m = new world.ChunkMesh();
				world.meshChunk(t, cx, cz, 0, snap, m, yf);
				world.MatInfo mi = world.matInfo(world.Mat.Ice);
				int n = 0;
				for (int v = 0; v * 3 < m.mesh.pos.Count; ++v)
					if (m.mesh.pos[v * 3 + 1] == 0 && m.mesh.nrm[v * 3 + 1] > 0.5f && m.mesh.col[v * 4] == mi.r &&
					    m.mesh.col[v * 4 + 1] == mi.g && m.mesh.col[v * 4 + 2] == mi.b)
						++n;
				CHECK(m.climate.water);
				CHECK(!m.climate.sameSnow(winter, summer));
				return n;
			}
			int winterTops = iceTops(winter), summerTops = iceTops(summer);
			printf("  ice top vertices in the pond's chunk: %d in winter, %d in summer\n", winterTops, summerTops);
			CHECK(winterTops > 0 && summerTops == 0);
		}
		// A save keeps the hole for the rest of the day; the next day it has frozen over.
		{
			string dir = "build/test_ice";
			removeAll(dir);
			string errors = "";
			CHECK(w.save(dir, ref errors));
			var info2 = new WorldInfo();
			CHECK(SurvivalWorld.readInfo(dir, ref info2, ref errors));
			var w2 = new SurvivalWorld(g_rules, g_features, info2);
			CHECK(w2.load(dir, ref errors));
			CHECK(w2.terrain().cell(hole.x, hole.y, hole.z) == world.Mat.Air);
		}
		w.setTime(40.5 * ds);
		CHECK(t.cell(hole.x, hole.y, hole.z) == world.Mat.Ice && !t.openWater(hole.x, hole.y, hole.z));
		w.setTime(15.5 * ds + 48 * ds);  // next summer: open water
		CHECK(t.cell(px, world.kIceY, pz) == world.Mat.Air && t.water(px, world.kIceY, pz));
		CHECK(t.surfaceY(px, pz) == t.column(px, pz).height);

		// ---- Snow comes up with the ground in winter, and packs into ice.
		w.setTime(39.5 * ds);
		pl.inv.clear();
		pl.inv.add(item("pb:stone_pick"), 1);
		bool gotSnow = false;
		for (long z = -half; z < half && !gotSnow; z += 53)
			for (long x = -half; x < half && !gotSnow; x += 47) {
				world.Column c = t.column(x, z);
				if (c.height < 2 || c.surface == world.Mat.Snow || c.surface == world.Mat.Ice || !world.snowy(x, z, c, winter))
					continue;
				if (t.surfaceY(x, z) != c.height) continue;
				pl.pos = new DVec3((x - 2.5) * world.kCellM, t.surfaceY(x - 3, z) * kPlateM, (z + 0.5) * world.kCellM);
				if (!w.canDig(new CellPos(x, c.height - 1, z)).ok) continue;
				r = w.dig(new CellPos(x, c.height - 1, z));
				gotSnow = r.ok && pl.inv.count(snow) == 1;
				if (gotSnow) printf("  dug a snowy %s: %s\n", world.matInfo(c.surface).name, r.message);
			}
		CHECK(gotSnow);
		pl.inv.add(snow, 3);
		float airHere = w.airTemperature(pl.pos);
		CHECK(w.queue(0, proc("pack_ice"), 1).ok);
		runFor(w, 7);
		printf("  packed snow into ice at %.1f C\n", airHere);
		CHECK(pl.inv.count(ice) >= 1 && pl.inv.count(snow) == 0);

		// ---- Back at the warm spawn at midsummer noon: an icebox, a drying rack and a salt pan.
		w.startNew();
		w.setTime(15.45 * ds);
		pl.inv.clear();
		pl.needs = new Needs();
		pl.inv.add(item("pb:icebox"), 1);
		uint box2 = placeNearby(w, 0);
		pl.inv.add(item("pb:crate"), 1);
		uint crate2 = placeNearby(w, 0);
		CHECK(box2 != 0 && crate2 != 0);
		if (box2 == 0 || crate2 == 0) return;
		pl.inv.add(meat, 2);
		CHECK(w.storeAll(crate2, true).ok);
		pl.inv.add(meat, 2);
		pl.inv.add(ice, 6);
		CHECK(w.storeAll(box2, true).ok);                     // food and ice
		CHECK(w.contents(box2)[0].item == meat && w.contents(box2)[1].item == ice);
		Keeping bk = w.keeping(w.station(box2));
		printf("  icebox: %.1f C outside, food at %.1f C\n", bk.tempC, bk.foodC());
		CHECK(bk.iced && bk.foodC() == kIceboxC && bk.tempC > 20);
		w.setTime(15.45 * ds + 0.4 * ds);
		w.catchUp(box2);
		w.catchUp(crate2);
		float boxMeat = w.contents(box2)[0].fresh, crateMeat = w.contents(crate2)[0].fresh;
		float iceLeft2 = w.contents(box2)[1].fresh;
		printf("  after 0.4 days: meat %.3f in the icebox, %.3f in the crate; ice %.3f left\n", boxMeat, crateMeat, iceLeft2);
		CHECK(boxMeat > 0.9f && crateMeat < boxMeat - 0.2f && iceLeft2 < 1 && iceLeft2 > 0.3f);

		// The drying rack works by day under open sky, faster where it's hot.
		w.setTime(16.42 * ds);
		pl.inv.clear();
		pl.inv.add(item("pb:drying_rack"), 1);
		uint rack = placeNearby(w, 0);
		CHECK(rack != 0);
		if (rack == 0) return;
		pl.inv.add(item("pb:flint_knife"), 1);
		pl.inv.add(meat, 2, -1, 0.8f);
		CHECK(w.queue(rack, proc("dry_meat"), 1).ok);
		Station rs = w.station(rack);
		float speed = w.stationSpeed(rs);
		string why = "";
		CHECK(w.stationWorking(rs, ref why));
		if (why.Length != 0) printf("  drying rack: %s\n", why);
		printf("  drying rack at %.1f C: %.2fx speed\n", w.airTemperature(w.stationCenter(rs)), speed);
		CHECK(speed >= SurvivalWorld.kSunSpeedMin && speed <= SurvivalWorld.kSunSpeedMax);
		runFor(w, 240 / speed + 2);
		CHECK(w.takeOutput(rack).ok);
		ItemIndex jerky = item("pb:jerky");
		CHECK(pl.inv.count(jerky) == 2);
		foreach (ItemStack st in pl.inv.slots)
			if (st.item == jerky) CHECK(abs(st.fresh - 0.8f) < 0.01f);  // it keeps the meat's freshness, and lasts
		w.setTime(17.0 * ds);  // midnight
		CHECK(!w.stationWorking(w.station(rack), ref why) && why == "Waiting for the sun");

		// Salt: a salt pan dries seawater; salted meat keeps for weeks and makes you thirsty.
		w.setTime(17.42 * ds);
		pl.inv.add(item("pb:salt_pan"), 1);
		uint pan = placeNearby(w, slotOf(w, item("pb:salt_pan")));
		CHECK(pan != 0);
		if (pan == 0) return;
		pl.inv.add(item("pb:pot_of_water"), 1);
		CHECK(w.queue(pan, proc("evaporate_salt"), 1).ok);
		runFor(w, 300 / w.stationSpeed(w.station(pan)) + 2);
		CHECK(w.takeOutput(pan).ok);
		ItemIndex salt = item("pb:salt"), salted = item("pb:salted_meat");
		CHECK(pl.inv.count(salt) == 2 && pl.inv.count(item("pb:fired_pot")) == 1);
		pl.inv.add(meat, 2);
		CHECK(w.queue(0, proc("salt_meat"), 1).ok);
		runFor(w, 5);
		CHECK(pl.inv.count(salted) == 2 && pl.inv.count(salt) == 1);
		CHECK(g_rules.item(salted).shelf == 60);
		pl.needs.hunger = 40;
		pl.needs.thirst = 50;
		r = w.consume(slotOf(w, salted));
		CHECK(r.ok && pl.needs.thirst < 41 && r.message.Contains("salty"));
	}

	// A world from the continents generators (version 4, new worlds in 0.15.1; version 5, rivers and seaways, every new
	// world from 0.16): you start on dry land, animals come out on dry ground, a hole dug near the far border stays dug,
	// and the world reloads as the version it was made with.
	static void testContinentWorld(int version) {
		CHECK(world.kGeneratorVersion == 5);
		var info = new WorldInfo();
		info.name = "Continents";
		info.gen.seed = 9;
		info.gen.generatorVersion = version;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		CHECK(w.info().gen.generatorVersion == version);
		Player pl = w.player();
		long px = (long)floor(pl.pos.x / world.kCellM), pz = (long)floor(pl.pos.z / world.kCellM);
		CHECK(w.terrain().surfaceY(px, pz) > 0 && !w.terrain().water(px, w.terrain().surfaceY(px, pz), pz));
		tickFine(w, 2.0f);
		CHECK(w.life().creatures().Count > 3);
		foreach (var c in w.life().creatures()) {
			long x = (long)floor(c.pos.x / world.kCellM), z = (long)floor(c.pos.z / world.kCellM);
			CHECK(!w.terrain().water(x, w.terrain().surfaceY(x, z), z));
		}
		// 40,000 km out.
		long fx = (long)(4.0e7 / world.kCellM) + 5, fz = -(long)(4.0e7 / world.kCellM) - 7;
		int top = (int)w.terrain().surfaceY(fx, fz);
		w.terrain().setCell(fx, top - 1, fz, world.Mat.Air);
		CHECK(w.terrain().surfaceY(fx, fz) == top - 1);
		string dir = "build/test_continents" + toStr(version);
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var info2 = new WorldInfo();
		double t2 = 0;
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
		CHECK(info2.gen.generatorVersion == version && info2.gen.seed == 9);
		var w2 = new SurvivalWorld(g_rules, g_features, info2, g_species);
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("load: %s\n", errors);
		CHECK(w2.terrain().surfaceY(fx, fz) == top - 1);
		CHECK(abs(w2.player().pos.x - pl.pos.x) < 1e-6 && abs(w2.player().pos.z - pl.pos.z) < 1e-6);
		printf("  continents (version %d): start in %s, %zu animals about; a hole 40,000 km out kept\n", version,
		       world.biomeName(w.terrain().column(px, pz).biome), w.life().creatures().Count);
	}

	// Puts a wooden part straight into the world's constructions (no connection needed), for building a test boat.
	static PartId putWorld(SurvivalWorld w, string id, IVec3 pos, Orientation rot = default) {
		var p = new PartInstance();
		p.id = w.scene().allocateId();
		p.def = g_parts.findPart(id);
		p.pos = pos;
		p.rot = rot;
		p.material = g_parts.findMaterial("pb:wood");
		var opt = new PlacementOptions();
		opt.requireConnection = false;
		string why = "";
		if (!w.scene().addPart(p, opt, ref why)) {
			printf("  can't put %s: %s\n", id, why);
			return 0;
		}
		w.scene().takeEvents();
		return p.id;
	}

	static void testVesselsInWorld() {
		var info = new WorldInfo();
		info.name = "Harbour";
		info.gen.seed = 6;  // starts near a shallow sea
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		world.Terrain t = w.terrain();
		// Open water at least 1.2 m deep for 12 m round a spot, the nearest to the start.
		bool deep(long x, long z) => t.column(x, z).height <= -10 && t.openWater(x, -1, z);
		long sx = (long)floor(w.player().pos.x / world.kCellM), sz = (long)floor(w.player().pos.z / world.kCellM);
		long bx = 0, bz = 0;
		bool found = false;
		for (int r = 0; r < 400 && !found; ++r)
			for (long i = -r; i <= r && !found; ++i)
				for (long k = -r; k <= r && !found; ++k) {
					if (max(llabs(i), llabs(k)) != r) continue;
					long x = sx + i * 24, z = sz + k * 24;
					if (!deep(x, z)) continue;
					bool all = true;
					for (long dx = -40; dx <= 40 && all; dx += 5)
						for (long dz = -40; dz <= 40 && all; dz += 5) all = deep(x + dx, z + dz);
					if (all) { bx = x; bz = z; found = true; }
				}
		CHECK(found);
		if (!found) return;

		// A boat 6 studs by 8 on one big plate (so everything on it is joined), walls three bricks high, on the sea at the
		// spot: a rudder astern, an oar each side, an anchor on the port wall.
		var B = new IVec3(bx * 10, 0, bz * 10);
		const int bw = 6, bl = 8, bricks = 3;
		const long top = 4 + bricks * 12;
		int parts = putWorld(w, "pb:plate_6x8", B) != 0 ? 1 : 0;
		for (int b = 0; b < bricks; ++b)
			for (int x = 0; x < bw; ++x)
				for (int z = 0; z < bl; ++z)
					if (x == 0 || z == 0 || x == bw - 1 || z == bl - 1)
						parts += putWorld(w, "pb:brick_1x1", new IVec3(B.x + x * 10, 4 + b * 12, B.z + z * 10)) != 0 ? 1 : 0;
		PartId rudder = putWorld(w, "pb:rudder", new IVec3(B.x + (bw / 2) * 10, top - 30, B.z - 20));
		parts += rudder != 0 ? 1 : 0;
		parts += putWorld(w, "pb:oar", new IVec3(B.x + (bw - 1) * 10 - 20, top - 27, B.z + (bl / 2) * 10)) != 0 ? 1 : 0;
		parts += putWorld(w, "pb:oar", new IVec3(B.x + 30, top - 27, B.z + (bl / 2) * 10 + 10), Orientation.yaw(2)) != 0 ? 1 : 0;
		parts += putWorld(w, "pb:anchor", new IVec3(B.x + (bw - 1) * 10, top - 20, B.z + 30)) != 0 ? 1 : 0;
		CHECK((int)w.scene().partCount() == parts);
		// You, on its floor, with a workbench and a few bricks to build aboard.
		Player pl = w.player();
		pl.pos = new DVec3((B.x + 45) * kTickM, 4 * kTickM, (B.z + 40) * kTickM);
		pl.inv.add(item("pb:workbench"), 1);
		PartIndex brick = g_parts.findPart("pb:brick_1x1");
		MaterialIndex wood = g_parts.findMaterial("pb:wood");
		pl.inv.addPart(brick, wood, 4);
		// A lone rudder isn't a boat.
		PartId lone = putWorld(w, "pb:rudder", new IVec3(B.x - 200, top - 30, B.z));
		CHECK(!w.canLaunch(lone).ok);
		w.scene().removePart(lone);
		w.scene().takeEvents();

		// Launch: every part goes aboard, none stay behind.
		Result can = w.canLaunch(rudder);
		CHECK(can.ok);
		if (!can.ok) printf("  can't launch: %s\n", can.message);
		uint vid = 0;
		Result launched = w.launch(rudder, ref vid);
		CHECK(launched.ok && vid != 0 && w.vessels().Count == 1);
		CHECK(w.scene().partCount() == 0);
		Vessel v = w.vessel(vid);
		if (v == null) return;
		CHECK((int)v.scene().partCount() == parts);
		CHECK(v.stats().rudders == 1 && v.stats().oars == 2 && v.stats().anchors == 1);
		var o = new IVec3(lround(v.pos.x / kTickM), lround(v.pos.y / kTickM), lround(v.pos.z / kTickM));
		IVec3 local(IVec3 wp) => new IVec3(wp.x - o.x, wp.y - o.y, wp.z - o.z);
		var deck = new DVec3((B.x - o.x + 45) * kTickM, (4 - o.y) * kTickM, (B.z - o.z + 40) * kTickM);  // beside the bench, on the floor
		var act = new Activity();
		act.aboard = vid;
		// You ride along where you stand (the client does this as you walk about).
		void ride(float seconds, bool atHelm) {
			for (float s = 0; s < seconds; s += 0.05f) {
				DVec3 at = v.toWorld(deck);
				if (atHelm) w.helmSpot(vid, ref at);
				pl.pos = at;
				w.tick(0.05f, act);
			}
		}
		ride(15, false);
		double floorY = v.toWorld(new DVec3((B.x - o.x) * kTickM, -o.y * kTickM, (B.z - o.z) * kTickM)).y;
		printf("  launched %d parts, %.0f kg: floor %.2f m under the sea, flooded %.2f\n", parts, v.stats().massKg, -floorY, v.flooded());
		CHECK(floorY < 0.05 && floorY > -0.8);
		CHECK(!v.capsized() && v.flooded() < 0.05f && !v.aground());

		// A workbench on its floor: it rides aboard and weighs the boat down.
		double before = v.stats().massKg;
		int bench = slotOf(w, item("pb:workbench"));
		IVec3 bl0 = local(new IVec3(B.x + 10, 4, B.z + 10));
		var benchCell = new CellPos(bl0.x / 10, bl0.y / 4, bl0.z / 10);
		CHECK(!w.canPlaceStationOn(vid, bench, new CellPos(benchCell.x, benchCell.y + 6, benchCell.z), 1).ok);  // in the air
		CHECK(!w.canPlaceStationOn(vid, bench, benchCell, 0).ok);                                               // into the wall
		Result placed = w.placeStationOn(vid, bench, benchCell, 1);
		CHECK(placed.ok);
		if (!placed.ok) printf("  can't place the workbench: %s\n", placed.message);
		CHECK(w.stations().Count != 0 && back(w.stations()).vessel == vid);
		CHECK(v.stats().massKg > before + 50);
		uint benchId = w.stations().Count == 0 ? 0 : back(w.stations()).id;
		ride(5, false);
		{
			Station st = w.station(benchId);
			if (st != null) {
				DVec3 c = w.stationCenter(st);
				CHECK(hypot(c.x - v.middle().x, c.z - v.middle().z) < v.radius());
				// You can aim at it from on deck.
				uint hitId = 0;
				double ht = 0;
				var eye = new DVec3(pl.pos.x, pl.pos.y + 1.6, pl.pos.z);
				var d = new DVec3(c.x - eye.x, c.y - eye.y, c.z - eye.z);
				double dl = hypot(d.x, d.y, d.z);
				CHECK(w.raycastStation(eye, new DVec3(d.x / dl, d.y / dl, d.z / dl), 6, ref hitId, ref ht) && hitId == benchId);
			}
		}

		// Building aboard: a brick on the port wall, and back off again.
		var extra = new PartInstance();
		extra.def = brick;
		extra.material = wood;
		extra.pos = local(new IVec3(B.x, top, B.z + 50));
		Result put = w.placePartOn(vid, extra);
		CHECK(put.ok);
		if (!put.ok) printf("  can't build aboard: %s\n", put.message);
		CHECK((int)v.scene().partCount() == parts + 1 && pl.inv.partCount(brick, wood) == 3);
		extra.pos.y += 40;  // floating
		CHECK(!w.canPlacePartOn(vid, extra).ok);
		PartId added = 0;
		foreach (PartInstance p in v.scene().parts()) added = max(added, p.id);
		CHECK(w.dismantleFrom(vid, added).ok && pl.inv.partCount(brick, wood) == 4 && (int)v.scene().partCount() == parts);
		// What you stand on, seen from the world: the floor is under your feet.
		double under = 0;
		DVec3 feet = v.toWorld(deck);
		CHECK(w.vesselSolid(new DVec3(feet.x - 0.08, feet.y - 0.1, feet.z - 0.08), new DVec3(feet.x + 0.08, feet.y + 0.05, feet.z + 0.08), ref under));
		CHECK(fabs(under - feet.y) < 0.1);
		CHECK(!w.vesselSolid(new DVec3(feet.x - 0.08, feet.y + 0.3, feet.z - 0.08), new DVec3(feet.x + 0.08, feet.y + 1.5, feet.z + 0.08)));

		// The helm: row out, then steer.
		CHECK(w.takeHelm(vid).ok && w.helm() == vid);
		DVec3 start = v.middle(), fwd = v.forward();
		w.steer(new Helm { rudder = 0, row = 1, sails = false });
		ride(8, true);
		DVec3 end = v.middle();
		double ahead = (end.x - start.x) * fwd.x + (end.z - start.z) * fwd.z;
		printf("  rowed %.1f m in 8 s (%.2f m/s now)\n", ahead, v.speed());
		CHECK(ahead > 5 && v.speed() > 1);
		double heading = v.heading();
		w.steer(new Helm { rudder = 1, row = 1, sails = false });
		ride(4, true);
		double turned = v.heading() - heading;
		while (turned > 3.14159265358979) turned -= 2 * 3.14159265358979;
		while (turned < -3.14159265358979) turned += 2 * 3.14159265358979;
		printf("  tiller to starboard for 4 s: turned %.2f rad\n", turned);
		CHECK(turned < -0.3);
		w.leaveHelm();
		CHECK(w.helm() == 0 && v.helm.row == 0 && v.helm.rudder == 0);

		// The anchor.
		Result down = w.toggleAnchor(vid);
		CHECK(down.ok && v.anchored);
		if (!down.ok) printf("  anchor: %s\n", down.message);
		ride(10, false);
		var h = new DVec3();
		v.hawse(ref h);
		CHECK(hypot(h.x - v.anchorAt.x, h.z - v.anchorAt.z) < 6);

		// Saved and loaded: the boat where it was, with its parts, its anchor down and the workbench aboard.
		string dir = "build/test_vessels";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		CHECK(File.Exists(dir + "/vessels/v" + vid.ToString() + ".pbb"));
		var info2 = new WorldInfo();
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref errors));
		var w2 = new SurvivalWorld(g_rules, g_features, info2);
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("load: %s\n", errors);
		Vessel v2 = w2.vessel(vid);
		CHECK(v2 != null && w2.vessels().Count == 1);
		if (v2 != null) {
			CHECK(v2.scene().partCount() == v.scene().partCount() && v2.anchored);
			CHECK(hypot(v2.pos.x - v.pos.x, v2.pos.y - v.pos.y, v2.pos.z - v.pos.z) < 1e-6);
			CHECK(fabs(v2.stats().massKg - v.stats().massKg) < 1e-6);
		}
		Station st2 = w2.station(benchId);
		CHECK(st2 != null && st2.vessel == vid);
		// A vessel taken apart to the last part is gone, its file with it at the next save.
		Result picked = w.pickUpStation(benchId);
		CHECK(picked.ok);
		if (!picked.ok) printf("  can't pick up the bench: %s\n", picked.message);
		foreach (PartInstance p in new List<PartInstance>(v.scene().parts())) {
			pl.pos = v.ticksToWorld(new DVec3(p.pos.x, p.pos.y, p.pos.z));
			w.dismantleFrom(vid, p.id);
		}
		CHECK(w.vessels().Count == 0 && w.vessel(vid) == null);
		errors = "";
		CHECK(w.save(dir, ref errors));
		CHECK(!File.Exists(dir + "/vessels/v" + vid.ToString() + ".pbb"));
	}

	// A tool digs a patch up to 5x5 across the face: the cells the same tool digs, open on that side.
	static void testFarming() {
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		Player pl = w.player();
		world.Terrain t = w.terrain();
		for (int i = 0; i < pl.inv.slots.Length; ++i) pl.inv.slots[i] = new ItemStack();
		// Skill levels: the first comes quickly, the tenth takes long.
		CHECK(skillLevel(0) == 0 && skillLevel(19.9f) == 0 && skillLevel(20) == 1 && skillLevel(500) == 5 && skillLevel(2000) == 10 && skillLevel(1e6f) == 10);
		CHECK(skillNextLevelXp(0) == 20 && skillNextLevelXp(4) == 500);
		// A plot's crop has an id of its own, never a scattered feature's.
		CHECK(SurvivalWorld.isCropFeature(SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(10, 12))));
		CHECK(SurvivalWorld.isCropFeature(SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(-10, -12))));
		CHECK(SurvivalWorld.isCropFeature(SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(-1, 300000000))));
		CHECK(!SurvivalWorld.isCropFeature(SurvivalWorld.plotKey(10, 12)));
		CHECK(!SurvivalWorld.isCropFeature(((ulong)unchecked((uint)-5) << 32) | (uint)7));
		CHECK(SurvivalWorld.plotKey(7, -3) == SurvivalWorld.plotKey(6, -4));

		// A level patch of dirt, raised clear of the ground, in high summer.
		long px = (long)floor(pl.pos.x / world.kCellM), pz = (long)floor(pl.pos.z / world.kCellM);
		long cx = px + 6, cz = pz, top = (long)floor(pl.pos.y / kPlateM) + 12;
		for (long x = cx - 5; x <= cx + 5; ++x)
			for (long z = cz - 5; z <= cz + 5; ++z)
				for (long y = top - 4; y <= top + 3; ++y)
					t.setCell(x, y, z, abs(x - cx) <= 4 && abs(z - cz) <= 4 && y <= top && y >= top - 3 ? world.Mat.Dirt : world.Mat.Air);
		w.setTime(w.daySeconds() * (info.seasonDays * 1.5 + 0.4));
		pl.pos = new DVec3((cx - 3 + 0.5) * world.kCellM, (top + 1) * kPlateM, (cz + 0.5) * world.kCellM);
		var aim = new CellPos(cx, top, cz);
		var mid = new DVec3((cx + 1) * world.kCellM, (top + 1) * kPlateM, (cz + 1) * world.kCellM);
		int today = (int)floor(w.time() / w.daySeconds());
		float mean = w.dailyMeanAt(mid, today);
		printf("  farm: summer day mean %.1f C (low %.1f)\n", mean, w.dailyLowAt(mid, today));

		// Tilling needs a hoe; it turns the even-aligned 2 x 2 round the aimed cell.
		CHECK(!w.canTill(aim).ok && w.canTill(aim).message == "Needs a hoe");
		pl.inv.add(item("pb:wooden_hoe"), 1);
		float secs = 0;
		CHECK(w.canTill(aim, ref secs).ok && secs > 1 && secs < 6);
		CHECK(!w.canTill(new CellPos(cx, top - 1, cz)).ok);  // not the top of the ground
		CHECK(w.till(aim).ok);
		Plot plot = w.plotAt(aim);
		CHECK(plot != null);
		if (plot == null) return;
		CellPos corner = plot.cell;
		CHECK(corner.y == top && corner.x % 2 == 0 && corner.z % 2 == 0 && corner.x <= cx && corner.x + 1 >= cx);
		for (int dx = 0; dx < 2; ++dx)
			for (int dz = 0; dz < 2; ++dz) CHECK(t.cell(corner.x + dx, top, corner.z + dz) == world.Mat.Tilled);
		CHECK(plot.bare() && abs(plot.fertility - 60) < 0.01f && !plot.nearWater);
		CHECK(ReferenceEquals(w.plotAt(new CellPos(corner.x + 1, top + 1, corner.z + 1)), plot));  // the layer above counts too
		CHECK(!w.canTill(aim).ok && w.canTill(aim).message == "Already tilled");
		CHECK(w.skillXp(Skill.Farming) == 3);
		CHECK(w.plotText(plot).StartsWith("Tilled earth", StringComparison.Ordinal));

		// Sowing: a seed, on tilled earth, when it's warm enough.
		ItemIndex wheat = item("pb:wheat");
		pl.inv.add(wheat, 3);
		int seedSlot = slotOf(w, wheat);
		CHECK(!w.canSow(new CellPos(cx + 3, top, cz + 3), seedSlot).ok);  // not tilled
		CHECK(!w.canSow(aim, pl.inv.bestTool("hoe")).ok);                  // a hoe isn't a seed
		CHECK(w.canSow(aim, seedSlot).ok);
		CHECK(w.sow(aim, seedSlot).ok);
		CHECK(pl.inv.count(wheat) == 2);
		CHECK(!plot.bare() && g_rules.crop(plot.crop).id == "wheat");
		CHECK(!w.canSow(aim, seedSlot).ok);  // taken
		// The crop stands as a feature of the plot: found by id, listed with the chunk, not yet reapable.
		ulong cropId = SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(cx, cz));
		var cf = new world.Feature();
		CHECK(w.findFeature(cropId, ref cf) && cf.id == cropId && g_features.def(cf.def).crop && g_features.def(cf.def).id == "crop_wheat_0");
		CHECK(abs(cf.x - mid.x) < 1e-6 && abs(cf.z - mid.z) < 1e-6);
		{
			var fs = new List<world.Feature>();
			w.standingFeatures(floorDiv(cx, world.kChunkCells), floorDiv(cz, world.kChunkCells), fs);
			CHECK(fs.Count(f => f.id == cropId) == 1);
		}
		Result unripe = w.canHarvest(cropId);
		CHECK(!unripe.ok && unripe.message.Contains("days to go"));

		// Dry earth grows nothing; a pot of water wets it for two days (wheat).
		runFor(w, (float)w.daySeconds() + 1);
		pl.needs = new Needs();
		CHECK(plot.growth == 0 && plot.dryDays == 1);
		ItemIndex pot = item("pb:pot_of_water"), emptyPot = item("pb:fired_pot");
		pl.inv.add(pot, 1);
		CHECK(!w.canWater(aim, seedSlot).ok);
		CHECK(w.canWater(aim, slotOf(w, pot)).ok);
		CHECK(w.water(aim, slotOf(w, pot)).ok);
		CHECK(plot.water == 2 && plot.dryDays == 0 && t.cell(corner.x, top, corner.z) == world.Mat.TilledWet);
		CHECK(pl.inv.count(pot) == 0 && pl.inv.count(emptyPot) == 1);
		CHECK(w.plotText(plot).Contains("watered"));

		// Watered every day, it ripens in its twelve days (when the days are warm enough).
		int days = g_rules.crop(plot.crop).days;
		int warm = 0;
		for (int d = 0; d < days + 4 && !plot.ripe(); ++d) {
			pl.inv.add(pot, 1);
			w.water(aim, slotOf(w, pot));
			int di = (int)floor(w.time() / w.daySeconds());
			if (w.dailyMeanAt(mid, di) >= 5) ++warm;
			runFor(w, (float)w.daySeconds() + 1);
			pl.needs = new Needs();
		}
		printf("  farm: wheat ripe after %d warm days: growth %.2f, %s\n", warm, plot.growth, w.plotText(plot));
		CHECK(plot.ripe());
		CHECK(warm <= days + 1);
		CHECK(w.findFeature(cropId, ref cf) && g_features.def(cf.def).id == "crop_wheat_3");
		CHECK(w.canHarvest(cropId).ok);
		int before = pl.inv.count(wheat), straw = pl.inv.count(item("pb:straw"));
		float fert = plot.fertility;
		CHECK(w.harvest(cropId).ok);
		// Grain comes in as sheaves (to thresh for grain and straw) and a little loose grain to sow.
		CHECK(pl.inv.count(wheat) >= before + 1 && pl.inv.count(wheat) <= before + 2);
		CHECK(pl.inv.count(item("pb:wheat_sheaf")) >= 2 && pl.inv.count(item("pb:wheat_sheaf")) <= 3);
		CHECK(pl.inv.count(item("pb:straw")) == straw);
		CHECK(plot.bare() && plot.fertility < fert && plot.fertility > fert - 26);
		CHECK(!w.findFeature(cropId, ref cf));
		CHECK(w.skillXp(Skill.Farming) >= 9);

		// Left dry, a crop dies in three days; a dead crop is cleared by hand and the plot can be sown again.
		for (int i = 0; i < pl.inv.slots.Length; ++i)
			if (!pl.inv.slots[i].empty() && pl.inv.slots[i].item == pot) pl.inv.slots[i] = new ItemStack();
		CHECK(w.sow(aim, slotOf(w, wheat)).ok);
		for (int d = 0; d < 4; ++d) {
			runFor(w, (float)w.daySeconds() + 1);
			pl.needs = new Needs();
		}
		CHECK(plot.dead);
		CHECK(w.findFeature(cropId, ref cf) && cf.leaves == world.LeafStage.Bare);
		Result clear = w.canHarvest(cropId);
		CHECK(clear.ok && clear.message.StartsWith("Clear the dead", StringComparison.Ordinal));
		int had = pl.inv.count(wheat);
		CHECK(w.harvest(cropId).ok && pl.inv.count(wheat) == had && plot.bare());

		// Saving keeps plots and skills.
		CHECK(w.sow(aim, slotOf(w, wheat)).ok);
		string dir = "build/test_farm";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var info2 = new WorldInfo();
		double t2 = 0;
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
		var w2 = new SurvivalWorld(g_rules, g_features, info2);
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("farm load: %s\n", errors);
		CHECK(w2.plots().Count == 1);
		Plot p2 = w2.plotAt(aim);
		CHECK(p2 != null && !p2.bare() && g_rules.crop(p2.crop).id == "wheat" && abs(p2.fertility - plot.fertility) < 0.01f && p2.day == plot.day);
		CHECK(abs(w2.skillXp(Skill.Farming) - w.skillXp(Skill.Farming)) < 0.01f);
		CHECK(w2.terrain().cell(corner.x, top, corner.z) == world.Mat.Tilled);

		// Digging a plot out ends it; what's left of its earth is dirt again.
		pl.inv.add(item("pb:wooden_shovel"), 1);
		CHECK(w.dig(new CellPos(corner.x, top, corner.z), Dir.PosY, true).ok);
		CHECK(w.plotAt(aim) == null && w.plots().Count == 0);
		CHECK(t.cell(corner.x, top, corner.z) == world.Mat.Air && t.cell(corner.x + 1, top, corner.z + 1) == world.Mat.Dirt);
		CHECK(w.skillXp(Skill.Mining) > 0);
	}

	// From field to table (0.19.1): a sickle reaps the grain on the plots beside the one aimed at; compost feeds a plot;
	// sheaves are threshed with a flail, grain ground at a quern, flour baked in a lit bread oven, cabbage fermented in a
	// crock; straw composts and bundles into hay; salt flats give salt by hand.
	static void testFieldToTable() {
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		Player pl = w.player();
		world.Terrain t = w.terrain();
		for (int i = 0; i < pl.inv.slots.Length; ++i) pl.inv.slots[i] = new ItemStack();
		// A level patch of dirt in high summer, big enough for a 3 x 3 of plots.
		long px = (long)floor(pl.pos.x / world.kCellM), pz = (long)floor(pl.pos.z / world.kCellM);
		long cx = px + 7, cz = pz, top = (long)floor(pl.pos.y / kPlateM) + 12;
		for (long x = cx - 7; x <= cx + 7; ++x)
			for (long z = cz - 7; z <= cz + 7; ++z)
				for (long y = top - 4; y <= top + 3; ++y)
					t.setCell(x, y, z, abs(x - cx) <= 6 && abs(z - cz) <= 6 && y <= top && y >= top - 3 ? world.Mat.Dirt : world.Mat.Air);
		w.setTime(w.daySeconds() * (info.seasonDays * 1.5 + 0.4));
		long x0 = floorDiv(cx, 2) * 2 - 2, z0 = floorDiv(cz, 2) * 2 - 2;  // the 3 x 3 of plots' corner
		pl.pos = new DVec3((x0 - 1.5) * world.kCellM, (top + 1) * kPlateM, (z0 + 3) * world.kCellM);
		ItemIndex wheat = item("pb:wheat"), sheaf = item("pb:wheat_sheaf"), pot = item("pb:pot_of_water");
		pl.inv.add(item("pb:wooden_hoe"), 1);
		pl.inv.add(wheat, 9);
		int tilled = 0, sown = 0;
		for (int i = 0; i < 3; ++i)
			for (int k = 0; k < 3; ++k) {
				var c = new CellPos(x0 + 2 * i, top, z0 + 2 * k);
				pl.pos = new DVec3((c.x - 1.5) * world.kCellM, (top + 1) * kPlateM, (c.z + 1) * world.kCellM);
				tilled += w.till(c).ok ? 1 : 0;
				sown += w.sow(c, slotOf(w, wheat)).ok ? 1 : 0;
			}
		CHECK(tilled == 9 && sown == 9);
		pl.pos = new DVec3((x0 + 3) * world.kCellM, (top + 1) * kPlateM, (z0 + 3) * world.kCellM);  // in the middle, in reach of all
		Plot plotAt(int i, int k) => w.plotAt(new CellPos(x0 + 2 * i, top, z0 + 2 * k));
		// Water them all every day until every one is ripe.
		int days = 0;
		bool allRipe() {
			for (int i = 0; i < 3; ++i)
				for (int k = 0; k < 3; ++k)
					if (!plotAt(i, k).ripe()) return false;
			return true;
		}
		for (; days < 20 && !allRipe(); ++days) {
			for (int i = 0; i < 3; ++i)
				for (int k = 0; k < 3; ++k) {
					pl.inv.add(pot, 1);
					w.water(new CellPos(x0 + 2 * i, top, z0 + 2 * k), slotOf(w, pot));
				}
			for (int i = 0; i < pl.inv.slots.Length; ++i)
				if (!pl.inv.slots[i].empty() && (pl.inv.slots[i].item == item("pb:fired_pot") || pl.inv.slots[i].item == pot))
					pl.inv.slots[i] = new ItemStack();
			runFor(w, (float)w.daySeconds() + 1);
			pl.needs = new Needs();
		}
		printf("  field: nine plots of wheat ripe after %d days\n", days);
		CHECK(allRipe());
		// With a knife the middle plot alone is reaped; with a sickle, all nine, each wearing the sickle a use.
		ulong midId = SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(x0 + 2, z0 + 2));
		pl.inv.add(item("pb:flint_knife"), 1);
		Result can = w.canHarvest(midId);
		CHECK(can.ok && can.message.StartsWith("Reap the wheat (", StringComparison.Ordinal));
		pl.inv.add(item("pb:flint_sickle"), 1);
		int sickle = slotOf(w, item("pb:flint_sickle"));
		float uses = pl.inv.slots[sickle].durability;
		float secs = 0;
		can = w.canHarvest(midId, ref secs);
		CHECK(can.ok && can.message.StartsWith("Reap the wheat and 8 more", StringComparison.Ordinal) && secs < 2);
		Result r = w.harvest(midId);
		CHECK(r.ok && r.message.Contains("(9 plots)"));
		int bare = 0;
		for (int i = 0; i < 3; ++i)
			for (int k = 0; k < 3; ++k) bare += plotAt(i, k).bare() ? 1 : 0;
		CHECK(bare == 9);
		CHECK(pl.inv.count(sheaf) >= 18 && pl.inv.count(sheaf) <= 27);
		CHECK(pl.inv.count(wheat) >= 9 && pl.inv.count(wheat) <= 18);
		CHECK(pl.inv.slots[sickle].durability <= uses - 8);
		CHECK(w.skillXp(Skill.Farming) >= 9 * 3 + 9 + 9 * 5);

		// Compost feeds a worn plot, up to the cap; only compost, only on a plot.
		Plot mid = plotAt(1, 1);
		float fert = mid.fertility;
		CHECK(fert < 60);
		ItemIndex compost = item("pb:compost");
		CHECK(!w.canFertilize(new CellPos(x0 + 2, top, z0 + 2), sickle).ok);
		pl.inv.add(compost, 3);
		var midCell = new CellPos(x0 + 2, top, z0 + 2);
		CHECK(!w.canFertilize(new CellPos(cx + 6, top, cz + 6), slotOf(w, compost)).ok);
		CHECK(w.fertilize(midCell, slotOf(w, compost)).ok);
		CHECK(abs(mid.fertility - (fert + SurvivalWorld.kCompostFertility)) < 0.01f && pl.inv.count(compost) == 2);
		CHECK(w.fertilize(midCell, slotOf(w, compost)).ok && w.fertilize(midCell, slotOf(w, compost)).ok);
		CHECK(mid.fertility == 100 && pl.inv.count(compost) == 0);
		pl.inv.add(compost, 1);
		r = w.canFertilize(midCell, slotOf(w, compost));
		CHECK(!r.ok && r.message == "The earth is as rich as it gets");

		// Threshing: a flail on a threshing floor parts a sheaf into grain and straw.
		pl.inv.add(item("pb:threshing_floor"), 1);
		uint floorId = placeNearby(w, slotOf(w, item("pb:threshing_floor")));  // (floor in C++)
		CHECK(floorId != 0);
		if (floorId == 0) return;
		int sheaves = pl.inv.count(sheaf), grain = pl.inv.count(wheat);
		r = w.queue(floorId, proc("thresh_wheat"), 2);
		CHECK(!r.ok && r.message.Contains("flail"));
		pl.inv.add(item("pb:flail"), 1);
		int flail = slotOf(w, item("pb:flail"));
		float flailUses = pl.inv.slots[flail].durability;
		CHECK(w.queue(floorId, proc("thresh_wheat"), 2).ok);
		runFor(w, 2 * 4 / w.stationSpeed(w.station(floorId)) + 2);
		CHECK(w.takeOutput(floorId).ok);
		CHECK(pl.inv.count(sheaf) == sheaves - 2 && pl.inv.count(wheat) == grain + 4 && pl.inv.count(item("pb:straw")) == 2);
		CHECK(pl.inv.slots[flail].durability < flailUses);

		// Grinding at a quern, then baking in a lit bread oven.
		pl.inv.add(item("pb:quern"), 1);
		uint quern = placeNearby(w, slotOf(w, item("pb:quern")));
		CHECK(quern != 0);
		if (quern == 0) return;
		CHECK(w.queue(quern, proc("grind_wheat"), 2).ok);
		runFor(w, 2 * 8 / w.stationSpeed(w.station(quern)) + 2);
		CHECK(w.takeOutput(quern).ok);
		ItemIndex flour = item("pb:wheat_flour");
		CHECK(pl.inv.count(flour) == 4 && pl.inv.count(wheat) == grain + 4 - 6);
		pl.inv.add(item("pb:bread_oven"), 1);
		uint oven = placeNearby(w, slotOf(w, item("pb:bread_oven")));
		CHECK(oven != 0);
		if (oven == 0) return;
		pl.inv.add(pot, 1);
		string why = "";
		CHECK(!w.stationWorking(w.station(oven), ref why) && why == "Needs fuel");  // an oven bakes only while it's lit
		pl.inv.add(item("pb:log"), 2);
		CHECK(w.addFuel(oven, slotOf(w, item("pb:log")), 2).ok && w.setLit(oven, true).ok);
		CHECK(w.stationWorking(w.station(oven), ref why));
		CHECK(w.queue(oven, proc("bake_bread"), 1).ok);
		runFor(w, 20 / w.stationSpeed(w.station(oven)) + 2);
		CHECK(w.takeOutput(oven).ok);
		ItemIndex bread = item("pb:bread");
		CHECK(pl.inv.count(bread) == 2 && pl.inv.count(flour) == 1 && pl.inv.count(item("pb:fired_pot")) == 1);
		CHECK(g_rules.item(bread).isFood && g_rules.item(bread).food.hunger > g_rules.item(item("pb:flatbread")).food.hunger);
		pl.needs.hunger = 50;
		CHECK(w.consume(slotOf(w, bread)).ok && pl.needs.hunger > 70);

		// Sauerkraut in a crock (a knife to shred the cabbage), straw composted at a heap, hay for the animals.
		pl.inv.add(item("pb:crock"), 1);
		uint crock = placeNearby(w, slotOf(w, item("pb:crock")));
		CHECK(crock != 0);
		if (crock == 0) return;
		pl.inv.add(item("pb:cabbage"), 2);
		pl.inv.add(item("pb:salt"), 1);
		CHECK(w.queue(crock, proc("ferment_sauerkraut"), 1).ok);
		runFor(w, 240 / w.stationSpeed(w.station(crock)) + 2);
		CHECK(w.takeOutput(crock).ok);
		ItemIndex kraut = item("pb:sauerkraut");
		CHECK(pl.inv.count(kraut) == 3 && g_rules.item(kraut).shelf >= 60 && g_rules.item(kraut).food.nourishes());
		pl.inv.add(item("pb:compost_heap"), 1);
		uint heap = placeNearby(w, slotOf(w, item("pb:compost_heap")));
		CHECK(heap != 0);
		if (heap == 0) return;
		pl.inv.add(item("pb:straw"), 5);
		pl.inv.add(item("pb:leaves"), 1);
		CHECK(w.queue(heap, proc("compost_straw"), 1).ok);
		runFor(w, 90 / w.stationSpeed(w.station(heap)) + 2);
		CHECK(w.takeOutput(heap).ok);
		CHECK(pl.inv.count(compost) == 3 && pl.inv.count(item("pb:straw")) == 4);
		pl.inv.add(item("pb:cordage"), 1);
		CHECK(w.queue(0, proc("bundle_hay"), 1).ok);
		runFor(w, 5);
		CHECK(pl.inv.count(item("pb:hay")) == 2 && pl.inv.count(item("pb:straw")) == 0);
		bool grazer = false;
		foreach (var sd in g_species.defs()) grazer = grazer || sd.eats("pb:hay");
		CHECK(grazer);

		// Salt flats: a mineral feature of dry country, gathered by hand for salt.
		int sf = g_features.find("salt_flat");
		CHECK(sf >= 0);
		if (sf >= 0) {
			world.FeatureDef d = g_features.def((ushort)sf);
			CHECK(d.mineral && d.tool == "hand" && d.drops.Count == 1 && d.drops[0].item == "pb:salt" && d.regrowDays > 0);
			CHECK(d.density.Any(v => v > 0));
		}
	}

	static void testAreaDig() {
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		Player pl = w.player();
		world.Terrain t = w.terrain();
		for (int i = 0; i < pl.inv.slots.Length; ++i) pl.inv.slots[i] = new ItemStack();
		// A block of dirt 9x9 studs and 4 plates thick, raised clear of the ground and whatever grows on it.
		long px = (long)floor(pl.pos.x / world.kCellM), pz = (long)floor(pl.pos.z / world.kCellM);
		long cx = px + 6, cz = pz, top = (long)floor(pl.pos.y / kPlateM) + 12;
		void reset() {
			for (long x = cx - 6; x <= cx + 6; ++x)
				for (long z = cz - 6; z <= cz + 6; ++z)
					for (long y = top - 6; y <= top + 3; ++y)
						t.setCell(x, y, z, abs(x - cx) <= 4 && abs(z - cz) <= 4 && y <= top && y >= top - 3 ? world.Mat.Dirt : world.Mat.Air);
		}
		int count(CellPos c, Dir face, bool one = false) => w.digCells(c, face, one).Count;
		reset();
		var mid = new CellPos(cx, top, cz);

		// By hand, one cell.
		CHECK(count(mid, Dir.PosY) == 1);
		float hand = 0;
		CHECK(w.canDig(mid, Dir.PosY, false, ref hand).ok && hand > 0);

		// A shovel: the full 5x5 on top, centred on the aimed cell, which comes first.
		pl.inv.add(item("pb:wooden_shovel"), 1);
		int shovel = pl.inv.bestTool("shovel");
		CHECK(shovel >= 0);
		List<CellPos> cells = w.digCells(mid, Dir.PosY);
		CHECK(cells.Count == 25 && cells[0] == mid);
		bool square = true;
		foreach (CellPos c in cells) square = square && c.y == top && abs(c.x - cx) <= 2 && abs(c.z - cz) <= 2;
		CHECK(square);
		// Sneaking, just the one; the old calls dig one too.
		CHECK(count(mid, Dir.PosY, true) == 1);
		// Five single digs' time for twenty-five cells.
		float one = 0, area = 0;
		var shown = new List<CellPos>();
		CHECK(w.canDig(mid, Dir.PosY, true, ref one).ok);
		Result can = w.canDig(mid, Dir.PosY, false, ref area, shown);
		CHECK(can.ok && shown.Count == 25 && can.message.Contains("25 studs"));
		CHECK(abs(area - 5 * one) < 1e-3f && one < hand);
		// A single dig at the corner, then the patch: five times the tiredness and the wear.
		ItemIndex dirt = g_rules.digItem(world.Mat.Dirt);
		pl.needs.stamina = 100;
		float dur = pl.inv.slots[shovel].durability;
		CHECK(w.dig(new CellPos(cx + 4, top, cz + 4), Dir.PosY, true).ok);
		float wearOne = dur - pl.inv.slots[shovel].durability;
		CHECK(wearOne > 0 && abs(pl.needs.stamina - 97) < 1e-3f && pl.inv.count(dirt) == 1);
		pl.needs.stamina = 100;
		dur = pl.inv.slots[shovel].durability;
		Result r = w.dig(mid, Dir.PosY);
		printf("  dug a patch: %s\n", r.message);
		CHECK(r.ok && r.message.Contains("+ 25 "));
		CHECK(pl.inv.count(dirt) == 26);
		CHECK(abs(pl.needs.stamina - 85) < 1e-3f);
		CHECK(abs((dur - pl.inv.slots[shovel].durability) - 5 * wearOne) < 1e-3f);
		bool gone = true;
		foreach (CellPos c in cells) gone = gone && t.cell(c.x, c.y, c.z) == world.Mat.Air;
		CHECK(gone && t.cell(cx + 3, top, cz) == world.Mat.Dirt);
		// The layer below: only where it's open on top.
		CHECK(count(new CellPos(cx - 2, top - 1, cz - 2), Dir.PosY) == 9);

		// At the corner of the block the patch is cut short.
		reset();
		CHECK(count(new CellPos(cx + 4, top, cz + 4), Dir.PosY) == 9);
		// A cell with something on top of it is buried: left alone.
		t.setCell(cx + 2, top + 1, cz, world.Mat.Dirt);
		CHECK(count(mid, Dir.PosY) == 24);

		// Mixed ground: each tool takes only its own work, and only what it can break.
		reset();
		t.setCell(cx, top, cz, world.Mat.Stone);
		t.setCell(cx - 1, top, cz, world.Mat.Stone);
		t.setCell(cx + 1, top, cz, world.Mat.Basalt);
		CHECK(count(new CellPos(cx, top, cz + 1), Dir.PosY) == 22);  // the shovel leaves the rock
		pl.inv.add(item("pb:stone_pick"), 1);
		CHECK(count(mid, Dir.PosY) == 2);  // the stone, not the basalt or the earth
		int pick = pl.inv.bestTool("pick");
		pl.inv.slots[pick] = new ItemStack();
		pl.inv.add(item("pb:copper_pick"), 1);
		CHECK(count(mid, Dir.PosY) == 3);
		r = w.dig(mid, Dir.PosY);
		CHECK(r.ok && t.cell(cx + 1, top, cz) == world.Mat.Air && t.cell(cx, top, cz + 1) == world.Mat.Dirt);

		// Into the side of the block: five across and as many plates as there are, here four.
		reset();
		cells = w.digCells(new CellPos(cx + 4, top - 1, cz), Dir.PosX);
		CHECK(cells.Count == 20);
		bool wall = true;
		foreach (CellPos c in cells) wall = wall && c.x == cx + 4 && c.y >= top - 3 && c.y <= top && abs(c.z - cz) <= 2;
		CHECK(wall);
		CHECK(w.dig(new CellPos(cx + 4, top - 1, cz), Dir.PosX).ok && t.cell(cx + 4, top, cz + 2) == world.Mat.Air && t.cell(cx + 3, top, cz) == world.Mat.Dirt);
	}

	// Orchards (0.20): perennials grow to grown, then set fruit in season, year after year; picking leaves the plant.
	static void testOrchards() {
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		Player pl = w.player();
		world.Terrain t = w.terrain();
		for (int i = 0; i < pl.inv.slots.Length; ++i) pl.inv.slots[i] = new ItemStack();
		// The data: nine perennials, each with a planter that is an item, fruit seasons, and the fruit as its first yield.
		int perennials = 0;
		foreach (CropDef c in g_rules.crops()) {
			if (!c.perennial) continue;
			++perennials;
			CHECK(c.fruitSeasons != 0 && c.seed != kNoItem && c.yields.Count != 0 && g_rules.item(c.yields[0].item).food.hunger > 0);
			CHECK(g_features.find(c.stages[0]) >= 0 && g_features.find(c.stages[3]) >= 0);
		}
		CHECK(perennials == 9);
		CropIndex grape = g_rules.findCrop("grapes"), apple = g_rules.findCrop("apple"), peach = g_rules.findCrop("peach");
		CHECK(grape != kNoCrop && apple != kNoCrop && peach != kNoCrop);
		CHECK(g_rules.crop(apple).chill && !g_rules.crop(grape).chill && g_rules.crop(peach).lateFrost);
		// Wild fruit trees drop their fruit in season and a sapling.
		int appleTree = g_features.find("apple_tree");
		CHECK(appleTree >= 0);
		if (appleTree >= 0) {
			world.FeatureDef d = g_features.def((ushort)appleTree);
			bool fruit = false, hasSapling = false;  // (sapling in C++)
			foreach (world.FeatureDrop dr in d.drops) {
				if (dr.item == "pb:apples") fruit = dr.seasons != 0 && dr.seasons != world.kAllSeasons;
				if (dr.item == "pb:apple_sapling") hasSapling = true;
			}
			CHECK(fruit && hasSapling && d.tool == "hand" && d.regrowDays > 0);
		}

		// A level patch of dirt, raised clear of the ground, at the start of summer.
		long px = (long)floor(pl.pos.x / world.kCellM), pz = (long)floor(pl.pos.z / world.kCellM);
		long cx = px + 7, cz = pz, top = (long)floor(pl.pos.y / kPlateM) + 12;
		for (long x = cx - 7; x <= cx + 7; ++x)
			for (long z = cz - 7; z <= cz + 7; ++z)
				for (long y = top - 4; y <= top + 3; ++y)
					t.setCell(x, y, z, abs(x - cx) <= 6 && abs(z - cz) <= 6 && y <= top && y >= top - 3 ? world.Mat.Dirt : world.Mat.Air);
		w.setTime(w.daySeconds() * (info.seasonDays * 1.0 + 0.4));
		CHECK(w.calendar().season == Season.Summer && w.calendar().dayOfSeason == 1);
		long x0 = floorDiv(cx, 2) * 2 - 2, z0 = floorDiv(cz, 2) * 2 - 2;
		CellPos vineCell = new CellPos(x0, top, z0), berryCell = new CellPos(x0 + 2, top, z0), thirstyCell = new CellPos(x0 + 4, top, z0),
		        peachCell = new CellPos(x0, top, z0 + 2);
		pl.pos = new DVec3((x0 + 3) * world.kCellM, (top + 1) * kPlateM, (z0 + 2) * world.kCellM);  // in reach of all four
		ItemIndex cutting = item("pb:grape_cutting"), sapling = item("pb:peach_sapling"), pot = item("pb:pot_of_water"),
		          grapes = item("pb:grapes");
		pl.inv.add(item("pb:wooden_hoe"), 1);
		foreach (CellPos c in new[] { vineCell, berryCell, thirstyCell, peachCell }) CHECK(w.till(c).ok);
		// Planting: like sowing, with its own words.
		pl.inv.add(cutting, 3);
		Result r = w.canSow(vineCell, slotOf(w, cutting));
		CHECK(r.ok && r.message == "Plant a grape vine");
		r = w.sow(vineCell, slotOf(w, cutting));
		CHECK(r.ok && r.message.StartsWith("Planted a grape vine: 18 days to grow, then it bears in autumn", StringComparison.Ordinal));
		CHECK(w.sow(berryCell, slotOf(w, cutting)).ok);   // a second vine, to lose its fruit
		CHECK(w.sow(thirstyCell, slotOf(w, cutting)).ok);  // a third, never watered
		pl.inv.add(sapling, 1);
		r = w.sow(peachCell, slotOf(w, sapling));
		CHECK(r.ok && r.message.StartsWith("Planted a peach tree: 18 days to grow, then it bears in summer", StringComparison.Ordinal));
		Plot vine = w.plotAt(vineCell);
		Plot berries = w.plotAt(berryCell);
		Plot thirsty = w.plotAt(thirstyCell);
		Plot peachTree = w.plotAt(peachCell);
		CHECK(vine != null && berries != null && thirsty != null && peachTree != null);
		if (vine == null || berries == null || thirsty == null || peachTree == null) return;
		CHECK(vine.perennial && !vine.fruit && vine.chilled && vine.fruitedDay < 0 && !vine.ripe() && !vine.grown());
		CHECK(w.cropStage(vine) == 0 && w.plotText(vine).StartsWith("Grape vine, young, day 1 of 18", StringComparison.Ordinal));
		ulong vineId = SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(vineCell.x, vineCell.z));
		r = w.canHarvest(vineId);
		CHECK(!r.ok && r.message.Contains("before it can bear"));
		// A plot's crop feature wears the perennial's stage models.
		{
			var f = new world.Feature();
			CHECK(w.findFeature(vineId, ref f) && f.def == g_features.find("crop_grape_0") && f.leaves == world.LeafStage.Green);
		}

		// Water three of them every day: the vines and the tree are grown after 18 warm days; the unwatered vine is dead.
		var mid = new DVec3((x0 + 1) * world.kCellM, (top + 1) * kPlateM, (z0 + 1) * world.kCellM);
		_ = mid;
		int days = 0;
		void waterAll() {
			foreach (CellPos c in new[] { vineCell, berryCell, peachCell }) {
				pl.inv.add(pot, 1);
				w.water(c, slotOf(w, pot));
			}
			for (int i = 0; i < pl.inv.slots.Length; ++i)
				if (!pl.inv.slots[i].empty() && (pl.inv.slots[i].item == item("pb:fired_pot") || pl.inv.slots[i].item == pot))
					pl.inv.slots[i] = new ItemStack();
		}
		void nextDay() {
			runFor(w, (float)w.daySeconds() + 1);
			pl.needs = new Needs();
			++days;
		}
		for (; days < 30 && !vine.grown(); ) {
			waterAll();
			nextDay();
		}
		printf("  orchard: grape vine grown after %d days (%s); %s\n", days, w.plotText(vine), w.plotText(berries));
		CHECK(vine.grown() && days >= 18 && days <= 24);
		CHECK(berries.grown() && w.cropStage(berries) >= 2);
		CHECK(thirsty.dead && w.plotText(thirsty).StartsWith("Grape vine, dead", StringComparison.Ordinal));  // a young plant dies of thirst
		CHECK(peachTree.grown() && !peachTree.fruit && w.cropStage(peachTree) == 2);
		CHECK(w.plotText(peachTree).StartsWith("Peach tree, grown, bears in summer", StringComparison.Ordinal));
		r = w.canHarvest(SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(peachCell.x, peachCell.z)));
		CHECK(!r.ok && r.message == "Peach tree: bears in summer");
		// Autumn now: the vine sets fruit on the first wet, warm day.
		CHECK(w.calendar().season == Season.Autumn);
		for (int i = 0; i < 4 && !vine.fruit; ++i) {
			waterAll();
			nextDay();
		}
		CHECK(vine.fruit && vine.ripe() && w.cropStage(vine) == 3 && vine.fruitedDay >= 0);
		CHECK(w.plotText(vine).StartsWith("Grape vine, in fruit", StringComparison.Ordinal));
		{
			var f = new world.Feature();
			CHECK(w.findFeature(vineId, ref f) && f.def == g_features.find("crop_grape_3"));
		}
		// In fruit: picked by hand (no blade helps), the plant stays; a hoe won't grub it up while the fruit hangs.
		r = w.canTill(vineCell);
		CHECK(!r.ok && r.message == "Pick the fruit first");
		float secs = 0;
		r = w.canHarvest(vineId, ref secs);
		CHECK(r.ok && r.message.StartsWith("Pick the grapes (", StringComparison.Ordinal) && secs >= 2);
		float xp = w.skillXp(Skill.Farming);
		r = w.harvest(vineId);
		CHECK(r.ok && r.message.Contains("Grapes"));
		int got = pl.inv.count(grapes);
		CHECK(got >= 4 && got <= 8 + 3);
		CHECK(!vine.bare() && vine.grown() && !vine.fruit && vine.perennial && w.cropStage(vine) == 2);
		CHECK(w.skillXp(Skill.Farming) >= xp + 5);
		CHECK(w.plotText(vine).StartsWith("Grape vine, grown, picked this season", StringComparison.Ordinal));
		// It won't bear again this season; a dry grown vine doesn't die, it just sets no fruit.
		for (int i = 0; i < 5; ++i) nextDay();
		CHECK(!vine.dead && !vine.fruit && vine.dryDays == SurvivalWorld.kDryDaysToDie && vine.water <= 0);
		CHECK(w.plotText(vine).Contains(", dry,") && !w.plotText(vine).Contains("of 3 days"));

		// Saved and loaded, a perennial keeps its state.
		{
			string dir = "build/test_orchard";
			removeAll(dir);
			string errors = "";
			CHECK(w.save(dir, ref errors));
			var info2 = new WorldInfo();
			double t2 = 0;
			CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
			var w2 = new SurvivalWorld(g_rules, g_features, info2, g_species);
			CHECK(w2.load(dir, ref errors));
			if (errors.Length != 0) printf("orchard load: %s\n", errors);
			Plot v2 = w2.plotAt(vineCell);
			CHECK(v2 != null && v2.perennial && v2.crop == grape && v2.grown() && !v2.fruit && v2.fruitedDay == vine.fruitedDay &&
			      v2.chilled == vine.chilled && v2.blightDay == vine.blightDay);
			Plot b2 = w2.plotAt(peachCell);
			CHECK(b2 != null && b2.perennial && b2.crop == peach && b2.grown() && !b2.fruit);
		}

		// The chill and the late frost, set as a winter would: an apple needs a freezing night between crops, a peach's blossom
		// is lost to a frost just before summer.
		{
			Plot mp = peachTree;
			int today = (int)floor(w.time() / w.daySeconds());
			mp.blightDay = today;
			CHECK(w.plotText(peachTree).StartsWith("Peach tree, grown, a late frost took the blossom", StringComparison.Ordinal));
			r = w.canHarvest(SurvivalWorld.cropFeatureId(SurvivalWorld.plotKey(peachCell.x, peachCell.z)));
			CHECK(!r.ok && r.message == "Peach tree: a late frost took the blossom");
			mp.blightDay = -1;
			CHECK(w.plotText(peachTree).StartsWith("Peach tree, grown, bears in summer", StringComparison.Ordinal));
			// An apple tree, grown and unchilled, in autumn: it waits for the cold.
			var appleCell = new CellPos(x0 + 2, top, z0 + 2);
			pl.inv.add(item("pb:apple_sapling"), 1);
			if (w.till(appleCell).ok && w.sow(appleCell, slotOf(w, item("pb:apple_sapling"))).ok) {
				Plot ap = w.plotAt(appleCell);
				ap.growth = 1;
				ap.chilled = false;
				CHECK(w.plotText(ap).StartsWith("Apple tree, grown, needs a freezing night before it bears again", StringComparison.Ordinal));
				ap.chilled = true;
				CHECK(w.plotText(ap).StartsWith("Apple tree, grown, ", StringComparison.Ordinal) && !w.plotText(ap).Contains("freezing"));
			} else {
				printf("  orchard: could not plant the apple (%s)\n", w.canSow(appleCell, slotOf(w, item("pb:apple_sapling"))).message);
			}
		}

		// Grubbing up: a hoe clears a perennial that isn't in fruit, in twice the time of tilling.
		r = w.canTill(vineCell, ref secs);
		CHECK(r.ok && r.message.StartsWith("Grub up the grape vine (", StringComparison.Ordinal) && secs > 4);
		r = w.till(vineCell);
		CHECK(r.ok && r.message.StartsWith("Grubbed up the grape vine", StringComparison.Ordinal));
		CHECK(w.plotAt(vineCell) != null && w.plotAt(vineCell).bare() && !w.plotAt(vineCell).perennial);
		// Unpicked fruit drops after kRotDays: the second vine, left alone, loses its grapes (if it set them this autumn).
		{
			Plot bp = berries;
			if (!bp.fruit) {
				bp.fruit = true;
				bp.ripeDays = 0;
				bp.fruitedDay = (int)floor(w.time() / w.daySeconds());
			}
			CHECK(berries.ripe());
			for (int i = 0; i <= SurvivalWorld.kRotDays + 1; ++i) nextDay();
			CHECK(!berries.fruit && !berries.dead && berries.grown() && berries.ripeDays == 0);
		}
	}

	// Brewing (0.20.1): drinks from a crock and a barrel; drink goes to your head, warms you and slows your hands.
	static void testBrewing() {
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		Player pl = w.player();
		for (int i = 0; i < pl.inv.slots.Length; ++i) pl.inv.slots[i] = new ItemStack();
		w.setTime(w.daySeconds() * (info.seasonDays * 1.5 + 0.4));
		// Every drink is a food with a strength that quenches some thirst, and nourishes something.
		int drinks = 0;
		foreach (ItemDef d in g_rules.items())
			if (d.isFood && d.food.strength > 0) {
				++drinks;
				CHECK(d.food.thirst > 0 && d.food.nourishes() && d.shelf > 0);
			}
		CHECK(drinks == 7);
		// The crock ferments wine; the pot comes back.
		pl.inv.add(item("pb:crock"), 1);
		uint crock = placeNearby(w, slotOf(w, item("pb:crock")));
		CHECK(crock != 0);
		if (crock == 0) return;
		pl.inv.add(item("pb:grapes"), 6);
		pl.inv.add(item("pb:pot_of_water"), 1);
		CHECK(w.queue(crock, proc("ferment_wine"), 1).ok);
		runFor(w, 300 / w.stationSpeed(w.station(crock)) + 2);
		CHECK(w.takeOutput(crock).ok);
		ItemIndex wine = item("pb:wine");
		CHECK(pl.inv.count(wine) == 3 && pl.inv.count(item("pb:fired_pot")) == 1 && pl.inv.count(item("pb:grapes")) == 0);
		// A barrel (planks and cord at a workbench) ages it.
		ProcessDef bb = g_rules.process(proc("build_barrel"));
		CHECK(bb.station == g_rules.findStation("pb:workbench") && bb.outputs.Count == 1 && bb.outputs[0].item == item("pb:barrel"));
		pl.inv.add(item("pb:barrel"), 1);
		uint barrel = placeNearby(w, slotOf(w, item("pb:barrel")));
		CHECK(barrel != 0);
		if (barrel == 0) return;
		pl.inv.add(wine, 1);
		CHECK(w.queue(barrel, proc("age_wine"), 1).ok);
		runFor(w, 600 / w.stationSpeed(w.station(barrel)) + 2);
		CHECK(w.takeOutput(barrel).ok);
		ItemIndex aged = item("pb:aged_wine");
		CHECK(pl.inv.count(aged) == 4 && pl.inv.count(wine) == 0 && g_rules.item(aged).shelf > g_rules.item(wine).shelf);
		CHECK(g_rules.findProcess("barrel_wine") < g_rules.processes().Count && g_rules.findProcess("brew_ale") < g_rules.processes().Count &&
		      g_rules.findProcess("ferment_cider") < g_rules.processes().Count && g_rules.findProcess("brew_kvass") < g_rules.processes().Count);
		// Drinking: warmer, tipsy, then drunk, then sick with it; it wears off.
		pl.needs = new Needs();
		pl.needs.thirst = 50;
		CHECK(pl.tipsy == 0);
		var e = new Exposure();
		e.airC = 10;
		float feltSober = feltTemperature(e);
		e.tipsy = 100;
		CHECK(feltTemperature(e) > feltSober + 3);
		CHECK(tipsyWork(0) == 1 && tipsyWork(100) < 0.8f && tipsyWork(50) > tipsyWork(100));
		pl.inv.add(item("pb:wooden_hoe"), 1);
		Result r = w.consume(slotOf(w, aged));
		CHECK(r.ok && r.message.StartsWith("Drank aged wine", StringComparison.Ordinal) && r.message.Contains("tipsy"));
		CHECK(pl.tipsy > kTipsyLow && pl.tipsy < kDrunk && pl.needs.thirst > 50);
		float t1 = pl.tipsy;
		r = w.consume(slotOf(w, aged));  // two jugs: 56, still short of drunk
		CHECK(r.ok && pl.tipsy > t1 && pl.tipsy < kDrunk && pl.sick == 0);
		r = w.consume(slotOf(w, aged));  // three: drunk
		CHECK(r.ok && r.message.Contains("drunk") && pl.tipsy >= kDrunk && pl.sick == 0);
		r = w.consume(slotOf(w, aged));  // four: past the top, and sick with it
		CHECK(r.ok && r.message.Contains("one too many") && pl.sick > 0 && pl.tipsy == kDrunk);
		CHECK(pl.inv.count(aged) == 0);
		_ = t1;
		// Saved and loaded, you're still drunk.
		{
			string dir = "build/test_brew";
			removeAll(dir);
			string errors = "";
			CHECK(w.save(dir, ref errors));
			var info2 = new WorldInfo();
			double t2 = 0;
			CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
			var w2 = new SurvivalWorld(g_rules, g_features, info2, g_species);
			CHECK(w2.load(dir, ref errors));
			CHECK(abs(w2.player().tipsy - pl.tipsy) < 0.01f);
		}
		// It wears off: well under half in a couple of minutes, gone in eight.
		pl.sick = 0;
		runFor(w, 120);
		CHECK(pl.tipsy < kDrunk && pl.tipsy > 0);
		runFor(w, kTipsyFadeSeconds);
		CHECK(pl.tipsy == 0);
	}

	// Birds (0.21): what they leave, what they lay, the nests, and a tame hen's eggs collected from her.
	static void testBirds() {
		CHECK(g_species.size() == 26);
		foreach (string id in new[] { "pb:feather", "pb:down", "pb:poultry", "pb:roast_poultry", "pb:egg", "pb:fried_egg" })
			CHECK(g_rules.findItem(id) != kNoItem);
		CHECK(g_rules.item(item("pb:roast_poultry")).food.hunger > g_rules.item(item("pb:poultry")).food.hunger);
		CHECK(g_rules.item(item("pb:fried_egg")).food.hunger > g_rules.item(item("pb:egg")).food.hunger);
		CHECK(g_rules.item(item("pb:poultry")).food.health < 0 && g_rules.item(item("pb:roast_poultry")).food.health > 0);
		foreach (string id in new[] { "roast_poultry", "fry_eggs", "fletch_flint_arrows_feathers", "fletch_bone_arrows_feathers" })
			CHECK(g_rules.findProcess(id) < g_rules.processes().Count);
		CHECK(g_rules.process(proc("fletch_flint_arrows_feathers")).outputs[0].count > g_rules.process(proc("fletch_flint_arrows")).outputs[0].count);
		// Nests, with eggs in the laying seasons.
		foreach (string id in new[] { "nest", "nest_waterfowl" }) {
			world.FeatureDef d = null;
			foreach (world.FeatureDef f in g_features.defs())
				if (f.id == id) d = f;
			CHECK(d != null);
			if (d == null) continue;
			CHECK(d.models.Count == 2 && d.models[1].seasons != 0 && d.models[1].seasons != 15);
			bool eggs = false;
			foreach (world.FeatureDrop dr in d.drops) eggs = eggs || (dr.item == "pb:egg" && dr.max >= 2);
			CHECK(eggs);
			CHECK(d.regrowDays > 0);
		}
		// Every bird is a species with a model and what it leaves is an item.
		int birds = 0;
		foreach (life.SpeciesDef d in g_species.defs()) {
			if (!d.flies()) continue;
			++birds;
			CHECK(!empty(d.model));
			if (!empty(d.lays)) CHECK(g_rules.findItem(d.lays) != kNoItem);
			foreach (string f in d.tameFoods) CHECK(g_rules.findItem(f) != kNoItem);
		}
		CHECK(birds == 8);
		// A tame hen's eggs go into your pack from her card.
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		clearAnimals(w);
		uint hen = placeAnimal(w, "pb:wild_chicken", 2);
		CHECK(!w.collectEggs(hen).ok);
		w.life().makeTame(hen, w.time());
		CHECK(!w.collectEggs(hen).ok);
		w.life().findMut(hen).eggs = 3;
		int before = w.player().inv.count(item("pb:egg"));
		Result r = w.collectEggs(hen);
		CHECK(r.ok);
		CHECK(r.message.Contains("3 Eggs"));
		CHECK(w.player().inv.count(item("pb:egg")) == before + 3);
		CHECK(!w.collectEggs(hen).ok);
		// The world's habitat: water lies at sea level, and a tree is a perch.
		var perch = new DVec3();
		bool found = w.habitat().findPerch(w.player().pos, 60, ref perch);
		if (found) CHECK(perch.y > w.player().pos.y + 1.5);
	}

	static void testLivestock() {
		foreach (string id in new[] { "pb:beef", "pb:roast_beef", "pb:pork", "pb:roast_pork", "pb:mutton", "pb:roast_mutton", "pb:milk",
		                              "pb:wool", "pb:bucket", "pb:iron_shears" })
			CHECK(g_rules.findItem(id) != kNoItem);
		foreach (string id in new[] { "roast_beef", "roast_pork", "roast_mutton", "make_bucket", "forge_iron_shears" })
			CHECK(g_rules.findProcess(id) < g_rules.processes().Count);
		CHECK(g_rules.item(item("pb:iron_shears")).tool.kind == "shears");
		CHECK(g_rules.item(item("pb:milk")).food.thirst > 0 && g_rules.item(item("pb:roast_beef")).food.hunger > g_rules.item(item("pb:beef")).food.hunger);
		// Every livestock species is tameable with real items and leaves real items.
		int kept = 0;
		foreach (life.SpeciesDef d in g_species.defs()) {
			if (empty(d.milk.item) && empty(d.wool.item)) continue;
			++kept;
			CHECK(d.tameable() && !empty(d.model));
			if (!empty(d.milk.item)) CHECK(g_rules.findItem(d.milk.item) != kNoItem);
			if (!empty(d.wool.item)) CHECK(g_rules.findItem(d.wool.item) != kNoItem);
			foreach (string f in d.tameFoods) CHECK(g_rules.findItem(f) != kNoItem);
		}
		CHECK(kept == 4);  // cow, sheep, goat, llama (pigs are for meat)
		// Milk a cow with a bucket; shear a sheep with shears.
		var info = new WorldInfo();
		info.gen.seed = 4;
		info.gen.generatorVersion = 2;
		var w = new SurvivalWorld(g_rules, g_features, info, g_species);
		w.startNew();
		clearAnimals(w);
		uint cow = placeAnimal(w, "pb:cow", 2);
		uint sheep = placeAnimal(w, "pb:sheep", 2.5);
		Player p = w.player();
		int hand = p.hotbar;
		p.inv.slots[hand] = new ItemStack(item("pb:bucket"), 1, 0, 1);
		CHECK(!w.canMilk(cow).ok && !empty(w.canMilk(cow).message));  // wild: it tells you why
		w.life().makeTame(cow, w.time());
		w.life().makeTame(sheep, w.time());
		{
			life.Creature c = w.life().findMut(cow);
			c.young = false;
			c.female = false;
			CHECK(!w.canMilk(cow).ok && w.canMilk(cow).message.Contains("male"));
			c.female = true;
		}
		CHECK(w.canMilk(cow).ok);
		int milkBefore = w.player().inv.count(item("pb:milk"));
		Result r = w.milk(cow);
		CHECK(r.ok && r.message.Contains("Milk"));
		CHECK(w.player().inv.count(item("pb:milk")) == milkBefore + 4);
		CHECK(!w.milk(cow).ok && w.canMilk(cow).message.Contains("milked"));
		CHECK(!w.canShear(cow).ok && empty(w.canShear(cow).message));  // not holding shears, and a cow has no fleece
		p.inv.slots[hand] = new ItemStack(item("pb:iron_shears"), 1, 400, 1);
		float sharp = p.inv.slots[hand].durability;
		CHECK(!w.canShear(cow).ok && empty(w.canShear(cow).message));
		{
			life.Creature c = w.life().findMut(sheep);
			c.young = false;
		}
		CHECK(w.canShear(sheep).ok);
		r = w.shear(sheep);
		CHECK(r.ok && r.message.Contains("Wool"));
		CHECK(w.player().inv.count(item("pb:wool")) == 3);
		CHECK(w.life().find(sheep).shorn);
		CHECK(p.inv.slots[hand].durability < sharp);
		CHECK(!w.shear(sheep).ok && w.canShear(sheep).message.Contains("shorn"));
		// Saved with the world.
		string dir = "build/test_world_livestock";
		removeAll(dir);
		string errors = "";
		CHECK(w.save(dir, ref errors));
		var info2 = new WorldInfo();
		double t2 = 0;
		CHECK(SurvivalWorld.readInfo(dir, ref info2, ref t2, ref errors));
		var w2 = new SurvivalWorld(g_rules, g_features, info2, g_species);
		CHECK(w2.load(dir, ref errors));
		if (errors.Length != 0) printf("load: %s\n", errors);
		life.Creature s2 = w2.life().find(sheep);
		CHECK(s2 != null && s2.tame && s2.shorn && s2.shornAt == w.life().find(sheep).shornAt);
		life.Creature c2 = w2.life().find(cow);
		CHECK(c2 != null && c2.female && c2.milked == w.life().find(cow).milked);
	}

	public static void Run() {
		string errors = "";
		g_parts = new PartLibrary();
		g_features = new world.FeatureLibrary();
		g_rules = new Rules();
		g_species = new life.SpeciesLibrary();
		if (!g_parts.loadPack("data", ref errors) || !g_features.load("data/world/features.json", ref errors) ||
		    !g_rules.load("data/survival", g_parts, ref errors) || !g_species.load("data/life/species.json", ref errors)) {
			printf("can't load data: %s\n", errors);
			CHECK(false);
			return;
		}
		// Every item a feature drops exists.
		foreach (world.FeatureDef d in g_features.defs())
			foreach (world.FeatureDrop dr in d.drops) CHECK(g_rules.findItem(dr.item) != kNoItem);
		testRules();
		testInventory();
		testNeeds();
		testNutrition();
		testFeatureGround();
		testPlayThrough();
		testDemandingDeath();
		testWildlife();
		testTamingInWorld();
		testWeapons();
		testThrown();
		testGear();
		testSafeSpawn();
		testSkyAndCalendar();
		testSeasons();
		testSpoilage();
		testIceAndPreserving();
		testVesselsInWorld();
		testAreaDig();
		testFarming();
		testFieldToTable();
		testOrchards();
		testBrewing();
		testBirds();
		testLivestock();
		testContinentWorld(4);
		testContinentWorld(5);
	}
}
