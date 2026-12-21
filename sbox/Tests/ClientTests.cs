// The survival client's logic (Code/Core/Game/SurvivalClient*.cs, from src/game/SurvivalGame): driven here with a
// scripted keyboard and mouse (FakeControls) and a machine that's always ready (FakeHost), so its frame (loading,
// walking, looking, aiming, working, the hotbar, pausing, the inventory, placing a workstation, dying, autosaving and
// the helm) can be checked without s&box. The C++ has no such suite: SurvivalGame was checked by playing it.
using System.IO;
using PolyBrick;
using static PolyBrick.survival;

static class ClientTests {
	static PartLibrary g_parts;
	static world.FeatureLibrary g_features;
	static Rules g_rules;

	sealed class FakeControls : IControls {
		public readonly HashSet<Act> pressedNow = new(), held = new();
		public WalkInput move = new WalkInput();
		public List<ActionGroup> groups = new();
		public void setGroups(params ActionGroup[] on) { groups = new List<ActionGroup>(on); }
		public void enable(ActionGroup g, bool on) {
			if (on && !groups.Contains(g)) groups.Add(g);
			if (!on) groups.Remove(g);
		}
		public bool pressed(Act a) => pressedNow.Contains(a);
		public bool down(Act a) => held.Contains(a);
		public float wheel(Act a) => 0;
		public WalkInput walk() => move;
		public void resetToggles() { }
		public string keys(Act a) => "[" + a.ToString() + "]";
		public bool bindingInProgress() => false;
	}

	sealed class FakeHost : IClientHost {
		public float mouseX, mouseY;             // this frame's movement, then nothing
		public bool hidden, focused = true;
		public double clock;                     // a steady clock that ticks on each reading
		public int terrainUpdates, waterUpdates, hits, clears;
		public (float x, float y) mouseDelta() {
			var d = (mouseX, mouseY);
			mouseX = mouseY = 0;
			return d;
		}
		public bool cursorHidden() => hidden;
		public void showCursor(bool on) { hidden = !on; }
		public bool windowFocused() => focused;
		public bool typing() => false;
		public string screenshot() => "shots/one.png";
		public double nowMs() => clock += 0.05;
		public void terrainUpdate(DVec3 eye, float distance, float natureDistance, double snowYear) { terrainUpdates++; }
		public bool terrainReadyAround(DVec3 eye, int chunks) => true;
		public void waterUpdate(DVec3 eye, float distance, float dt, bool loading) { waterUpdates++; }
		public void hitEffect(life.HitEvent h, byte[] body, byte[] blood, string bloodEffects) { hits++; }
		public void effectsUpdate(float dt, Func<double, double, double> groundY) { }
		public void effectsClear() { clears++; }
	}

	const float kDt = 1.0f / 30;

	static SurvivalClient makeClient(SurvivalWorld w, string dir, out FakeControls pc, out FakeHost host) {
		var s = new ClientSettings();
		s.terrainDistance = 40;   // a small ring of features: quick to load
		s.headBob = false;        // the eye exactly 1.62 m over the feet, for aiming
		pc = new FakeControls();
		host = new FakeHost();
		return new SurvivalClient(g_rules, g_features, s, pc, host, dir, w);
	}

	static void frames(SurvivalClient c, int n) {
		for (int i = 0; i < n; ++i) c.update(kDt);
	}

	// One frame with these actions pressed.
	static void press(SurvivalClient c, FakeControls pc, params Act[] acts) {
		foreach (Act a in acts) pc.pressedNow.Add(a);
		c.update(kDt);
		pc.pressedNow.Clear();
	}

	// Turns the view to look at a point (metres), as the eye is now.
	static void aimAt(SurvivalClient c, DVec3 p) {
		DVec3 e = c.eye();
		double dx = p.x - e.x, dy = p.y - e.y, dz = p.z - e.z;
		c.setLook((float)atan2(dx, dz), (float)atan2(dy, hypot(dx, dz)));
	}

	static DVec3 ground(SurvivalWorld w, long cx, long cz) =>
		new DVec3((cx + 0.5) * world.kCellM, w.terrain().surfaceY(cx, cz) * kPlateM, (cz + 0.5) * world.kCellM);

	static bool lastSaid(SurvivalClient c, string text) => c.messages_.Count != 0 && c.messages_[^1].text == text;

	static void removeAll(string p) {
		if (Directory.Exists(p)) Directory.Delete(p, true);
	}

	static void testFrame() {
		var info = new WorldInfo();
		info.name = "Client";
		info.gen.seed = 2024;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		string dir = tempDir + "/pb_client_tests";
		removeAll(dir);
		SurvivalClient c = makeClient(w, dir, out FakeControls pc, out FakeHost host);
		Player pl = w.player();
		CHECK(c.loading());
		CHECK(c.messages_.Count == 1 && c.messages_[0].text == "Welcome to Client. Press F1 for controls.");

		// ---- Loading: the ground is ready at once; the player stands on it, not in it ----
		c.update(kDt);
		CHECK(!c.loading());
		CHECK(host.terrainUpdates == 1 && host.waterUpdates == 1);
		CHECK(c.featureCache_.Count > 0);
		DVec3 p = pl.pos;
		CHECK(!c.solidBox(new DVec3(p.x - 0.3, p.y + 0.01, p.z - 0.3), new DVec3(p.x + 0.3, p.y + 1.8, p.z + 0.3)));
		frames(c, 30);
		CHECK(c.walk_.grounded);
		CHECK(host.hidden);   // playing: the cursor is captured
		p = pl.pos;
		CHECK(!c.solidBox(new DVec3(p.x - 0.3, p.y + 0.01, p.z - 0.3), new DVec3(p.x + 0.3, p.y + 1.8, p.z + 0.3)));
		double t = 0;
		CHECK(c.solidBox(new DVec3(p.x - 0.3, p.y - 0.2, p.z - 0.3), new DVec3(p.x + 0.3, p.y + 0.05, p.z + 0.3), ref t) && abs(t - p.y) < 0.13);

		// ---- Looking: the mouse turns the view ----
		c.setLook(0, 0);
		host.mouseX = 100;
		host.mouseY = -50;
		c.update(kDt);
		CHECK(abs(c.walk_.yaw - (-100 * 0.0024f)) < 1e-5f);
		CHECK(abs(c.walk_.pitch - 50 * 0.0024f) < 1e-5f);
		c.settings_.invertY = true;
		host.mouseY = -50;
		c.update(kDt);
		CHECK(abs(c.walk_.pitch) < 1e-5f);
		c.settings_.invertY = false;

		// ---- Walking: forward, in the way the view faces (some way of the four is open) ----
		bool walked = false;
		for (int k = 0; k < 4 && !walked; ++k) {
			c.setLook((float)(k * PI / 2), 0);
			DVec3 a = pl.pos;
			pc.move.forward = 1;
			frames(c, 45);
			pc.move.forward = 0;
			frames(c, 10);
			DVec3 b = pl.pos;
			DVec3 f = c.walk_.flatForward();
			walked = (b.x - a.x) * f.x + (b.z - a.z) * f.z > 2.0;
		}
		CHECK(walked);
		{
			DVec3 a = pl.pos;
			c.setScript(true, false);   // the scripted W
			frames(c, 30);
			c.setScript(false, false);
			CHECK(hypot(pl.pos.x - a.x, pl.pos.z - a.z) > 0.5);
		}

		// ---- Aiming at the ground in front of you (some way round is clear of rocks and plants) ----
		pl.inv.add(g_rules.findItem("pb:stone_axe"), 1);
		pl.inv.add(g_rules.findItem("pb:stone_pick"), 1);
		frames(c, 10);
		bool aimed = false;
		for (int k = 0; k < 8 && !aimed; ++k) {
			c.setLook((float)(k * PI / 4), -1.0f);
			c.update(kDt);
			aimed = c.target_.kind == SurvivalClient.TargetKind.Terrain;
		}
		CHECK(aimed);
		CHECK(!empty(c.targetText_) && c.target_.distance < SurvivalWorld.kReach);
		CHECK(c.target_.face == Dir.PosY);
		CHECK(c.digArea_.Count >= 1 && empty(c.targetWhy_));   // a dig there breaks at least the aimed stud

		// ---- The hotbar ----
		press(c, pc, Act.Slot3);
		CHECK(pl.hotbar == 2);
		press(c, pc, Act.NextItem);
		CHECK(pl.hotbar == 3);
		press(c, pc, Act.PrevItem);
		press(c, pc, Act.PrevItem);
		CHECK(pl.hotbar == 1);
		press(c, pc, Act.Slot1);
		CHECK(pl.hotbar == 0);

		// ---- Pausing: the world stands still ----
		press(c, pc, Act.Pause);
		CHECK(c.paused_);
		c.update(kDt);   // (the cursor is let go the frame after: update reads uiOpen before the keys, as the C++ does)
		CHECK(!host.hidden);
		double t0 = w.time();
		DVec3 at = pl.pos;
		pc.move.forward = 1;
		frames(c, 20);
		pc.move.forward = 0;
		CHECK(w.time() == t0 && pl.pos.x == at.x && pl.pos.z == at.z);
		press(c, pc, Act.Pause);
		CHECK(!c.paused_);
		frames(c, 2);
		CHECK(w.time() > t0 && host.hidden);
		// Switching to another window pauses.
		host.focused = false;
		c.update(kDt);
		CHECK(c.paused_);
		host.focused = true;
		press(c, pc, Act.Pause);
		CHECK(!c.paused_);

		// ---- The inventory: open, it takes the keys from walking ----
		press(c, pc, Act.Inventory);
		CHECK(c.showInventory_);
		c.update(kDt);
		CHECK(!host.hidden);
		at = pl.pos;
		pc.move.forward = 1;
		frames(c, 20);
		pc.move.forward = 0;
		CHECK(hypot(pl.pos.x - at.x, pl.pos.z - at.z) < 0.05);
		press(c, pc, Act.Inventory);
		CHECK(!c.showInventory_);
		press(c, pc, Act.Inventory);
		press(c, pc, Act.Pause);   // Esc shuts the inventory before it pauses
		CHECK(!c.showInventory_ && !c.paused_);
		press(c, pc, Act.Help);
		CHECK(c.showHelp_);
		press(c, pc, Act.Help);
		press(c, pc, Act.Screenshot);
		CHECK(lastSaid(c, "Screenshot saved to shots/one.png"));

		// ---- Working: holding Work on something growing near you gathers it ----
		bool gathered = false;
		int tried = 0;
		var candidates = new List<world.Feature>();
		foreach (var kv in c.featureCache_) candidates.AddRange(kv.Value);
		sort(candidates, (a, b) => a.id < b.id);
		foreach (world.Feature f in candidates) {
			if (gathered || tried > 40) break;
			world.FeatureDef def = g_features.def(f.def);
			if (def.drops.Count == 0) continue;
			// Stand 1.6 m west of it, on the ground, and look at its middle.
			long fx = (long)floor((f.x - 1.6) / world.kCellM), fz = (long)floor(f.z / world.kCellM);
			pl.pos = ground(w, fx, fz);
			c.walk_.vel = new DVec3();
			frames(c, 3);
			double h = max(0.25, (double)def.height * f.scale);
			aimAt(c, new DVec3(f.x, f.y + min(h * 0.5, 1.2), f.z));
			c.update(kDt);
			if (c.target_.kind != SurvivalClient.TargetKind.Feature || c.target_.feature.id != f.id) continue;
			float secs = 0;
			if (!w.canHarvest(f.id, ref secs).ok) continue;
			++tried;
			int before = 0;
			foreach (ItemStack s in pl.inv.slots) before += s.empty() ? 0 : s.count;
			pc.held.Add(Act.Work);
			int n = (int)(secs / kDt) + 10;
			for (int i = 0; i < n && !gathered; ++i) {
				aimAt(c, new DVec3(f.x, f.y + min(h * 0.5, 1.2), f.z));
				c.update(kDt);
				CHECK(c.work_ >= 0);
				gathered = !w.canHarvest(f.id).ok;
			}
			pc.held.Remove(Act.Work);
			int after = 0;
			foreach (ItemStack s in pl.inv.slots) after += s.empty() ? 0 : s.count;
			if (gathered) {
				CHECK(after > before);
				CHECK(c.work_ == 0 && c.workKey_ == "");
				CHECK(c.messages_.Count != 0 && !c.messages_[^1].bad);
			}
		}
		CHECK(gathered);

		// ---- A workstation from the hotbar, set down on flat ground in front of you ----
		ItemIndex bench = g_rules.findItem("pb:workbench");
		CHECK(bench != kNoItem);
		pl.inv.slots[4] = new ItemStack(bench, 1, -1, 1);
		press(c, pc, Act.Slot5);
		CHECK(pl.hotbar == 4);
		int stations = w.stations().Count;
		bool placed = false;
		long px = (long)floor(pl.pos.x / world.kCellM), pz = (long)floor(pl.pos.z / world.kCellM);
		for (int r = 4; r < 60 && !placed; r += 3)
			for (int k = 0; k < 8 && !placed; ++k) {
				long tx = px + (long)lround(r * cos(k * PI / 4)), tz = pz + (long)lround(r * sin(k * PI / 4));
				long ty = w.terrain().surfaceY(tx, tz) - 1;   // the top cell
				world.CellPos lo = new world.CellPos(), hi = new world.CellPos();
				w.stationBox(g_rules.item(bench).placesStation, new world.CellPos(0, 0, 0), c.stationRot_, ref lo, ref hi);
				var cell = new world.CellPos(tx - hi.x / 2, ty + 1, tz - hi.z / 2);
				// Stand back from it (west), on the ground.
				long sx = tx - 10;
				pl.pos = ground(w, sx, tz);
				c.walk_.vel = new DVec3();
				frames(c, 3);
				if (!w.canPlaceStation(pl.hotbar, cell, c.stationRot_).ok) continue;
				aimAt(c, new DVec3((tx + 0.5) * world.kCellM, (ty + 1) * kPlateM, (tz + 0.5) * world.kCellM));
				c.update(kDt);
				world.CellPos ghost = new world.CellPos();
				if (!c.stationGhost(ref ghost) || ghost != cell) continue;
				press(c, pc, Act.UseItem);
				placed = w.stations().Count == stations + 1;
				CHECK(placed);
				if (placed) CHECK(w.stations()[^1].cell == cell && pl.inv.slots[4].empty());
			}
		CHECK(placed);
		if (placed) {
			// Aimed at, it says so; Interact opens it.
			Station st = w.stations()[^1];
			aimAt(c, new DVec3((st.cell.x + 0.5) * world.kCellM, (st.cell.y + 2) * kPlateM, (st.cell.z + 0.5) * world.kCellM));
			c.update(kDt);
			CHECK(c.target_.kind == SurvivalClient.TargetKind.Station);
			if (c.target_.kind == SurvivalClient.TargetKind.Station) {
				CHECK(c.targetText_.StartsWith(g_rules.station(st.def).name));
				press(c, pc, Act.Interact);
				CHECK(c.stationWindow_ == st.id);
				c.update(kDt);
				CHECK(!host.hidden);
				press(c, pc, Act.Pause);
				CHECK(c.stationWindow_ == 0);
			}
		}

		// ---- Building mode: no parts, nothing to hold ----
		press(c, pc, Act.BuildMode);
		CHECK(c.buildMode_ && lastSaid(c, "Building: [PlacePart] places, [TurnPart] turns, [TipPart] tips, [Inventory] picks a part"));
		c.update(kDt);
		CHECK(pc.groups.Contains(ActionGroup.Building) && pc.groups.Contains(ActionGroup.OnFoot));
		press(c, pc, Act.Pause);
		CHECK(!c.buildMode_ && !c.paused_);

		// ---- Autosave: the world's folder ----
		c.settings_.autosaveMinutes = 1;
		c.autosave_ = 59.99f;
		c.update(kDt);
		CHECK(lastSaid(c, "Saved"));
		CHECK(File.Exists(dir + "/world.json") && File.Exists(dir + "/terrain.json"));
		CHECK(c.autosave_ == 0);
		{
			var info2 = new WorldInfo();
			var w2 = new SurvivalWorld(g_rules, g_features, info2);
			string err = "";
			CHECK(w2.load(dir, ref err));
			CHECK(abs(w2.player().yaw - c.walk_.yaw) < 1e-6f && w2.stations().Count == w.stations().Count);
		}

		// ---- Dying: the message says what did it ----
		pl.killedBy = "Bear";
		pl.needs.health = 0;
		c.update(kDt);
		CHECK(pl.dead);
		CHECK(lastSaid(c, "You were killed by a bear.") && c.messages_[^1].bad);
		c.update(kDt);
		CHECK(!host.hidden);   // the death screen wants the mouse
		press(c, pc, Act.Inventory);
		CHECK(!c.showInventory_);   // not while dead
		w.respawn();
		c.update(kDt);
		CHECK(!pl.dead);
		pl.killedBy = "";
		pl.needs.health = 0;
		c.update(kDt);
		CHECK(lastSaid(c, "You died."));
		w.respawn();
		pl.killedBy = "Elk";
		pl.needs.health = 0;
		c.update(kDt);
		CHECK(lastSaid(c, "You were killed by an elk."));
		w.respawn();
		c.update(kDt);
		// Only the last six messages stay, and they fade.
		for (int i = 0; i < 10; ++i) c.say("m" + i);
		CHECK(c.messages_.Count == 6 && c.messages_[0].text == "m4");
		frames(c, (int)(c.settings_.messageSeconds / kDt) + 5);
		CHECK(c.messages_.Count == 0);

		CHECK(SurvivalClient.clockText(0.25f) == "06:00" && SurvivalClient.clockText(0.999f) == "23:58");
		CHECK(c.itemLabel(g_rules.findItem("pb:stone_axe")) == "Stone\naxe");
		c.shutdown();
		CHECK(host.clears == 1 && !host.hidden);
		removeAll(dir);
	}

	static PartId putWorld(SurvivalWorld w, string id, IVec3 pos, Orientation rot) {
		var p = new PartInstance();
		p.id = w.scene().allocateId();
		p.def = g_parts.findPart(id);
		p.pos = pos;
		p.rot = rot;
		p.material = g_parts.findMaterial("pb:wood");
		var opt = new PlacementOptions();
		opt.requireConnection = false;
		string why = "";
		if (!w.scene().addPart(p, opt, ref why)) return 0;
		w.scene().takeEvents();
		return p.id;
	}

	// The harbour boat of the vessel reference run (Reference.cs vesselRun), rowed from its helm through the client.
	static void testHelm() {
		var info = new WorldInfo();
		info.name = "Harbour";
		info.gen.seed = 6;
		info.gen.generatorVersion = 5;
		var w = new SurvivalWorld(g_rules, g_features, info);
		w.startNew();
		world.Terrain t = w.terrain();
		bool deep(long x, long z) => t.column(x, z).height <= -10 && t.openWater(x, -1, z);
		long sx = (long)floor(w.player().pos.x / world.kCellM), sz = (long)floor(w.player().pos.z / world.kCellM);
		long bx = 0, bz = 0;
		bool found = false;
		for (int r = 0; r < 400 && !found; ++r)
			for (long i = -r; i <= r && !found; ++i)
				for (long k = -r; k <= r && !found; ++k) {
					if (Math.Max(Math.Abs(i), Math.Abs(k)) != r) continue;
					long x = sx + i * 24, z = sz + k * 24;
					if (!deep(x, z)) continue;
					bool all = true;
					for (long dx = -40; dx <= 40 && all; dx += 5)
						for (long dz = -40; dz <= 40 && all; dz += 5) all = deep(x + dx, z + dz);
					if (all) { bx = x; bz = z; found = true; }
				}
		CHECK(found);
		if (!found) return;
		var B = new IVec3(bx * 10, 0, bz * 10);
		const int bw = 6, bl = 8, bricks = 3;
		const long top = 4 + bricks * 12;
		putWorld(w, "pb:plate_6x8", B, new Orientation());
		for (int b = 0; b < bricks; ++b)
			for (int x = 0; x < bw; ++x)
				for (int z = 0; z < bl; ++z)
					if (x == 0 || z == 0 || x == bw - 1 || z == bl - 1) putWorld(w, "pb:brick_1x1", new IVec3(B.x + x * 10, 4 + b * 12, B.z + z * 10), new Orientation());
		PartId rudder = putWorld(w, "pb:rudder", new IVec3(B.x + (bw / 2) * 10, top - 30, B.z - 20), new Orientation());
		putWorld(w, "pb:oar", new IVec3(B.x + (bw - 1) * 10 - 20, top - 27, B.z + (bl / 2) * 10), new Orientation());
		putWorld(w, "pb:oar", new IVec3(B.x + 30, top - 27, B.z + (bl / 2) * 10 + 10), Orientation.yaw(2));
		putWorld(w, "pb:mast", new IVec3(B.x + 20, 4, B.z + 60), new Orientation());
		putWorld(w, "pb:sail", new IVec3(B.x + 20 + 5 - 32, 4 + 116 - 74, B.z + 60), new Orientation());
		Player pl = w.player();
		pl.pos = new DVec3((B.x + 45) * kTickM, 4 * kTickM, (B.z + 40) * kTickM);
		uint vid = 0;
		CHECK(w.launch(rudder, ref vid).ok);
		Vessel v = w.vessel(vid);
		CHECK(v != null);
		if (v == null) return;
		string dir = tempDir + "/pb_client_helm";
		removeAll(dir);
		SurvivalClient c = makeClient(w, dir, out FakeControls pc, out FakeHost host);
		c.settings_.autosaveMinutes = 0;
		c.setNoInput(true);
		c.update(kDt);   // loaded
		CHECK(!c.loading());
		CHECK(w.takeHelm(vid).ok);
		c.setScriptHelm(1, 0, false);
		DVec3 start = v.pos;
		frames(c, 300);
		CHECK(w.helm() == vid && c.aboard_ == vid);
		CHECK(hypot(v.pos.x - start.x, v.pos.z - start.z) > 2.0);
		CHECK(v.speed() > 0.2);
		CHECK(c.oarPhase_ > 0 && pc.groups.Count == 1 && pc.groups[0] == ActionGroup.Vehicle);
		DVec3 spot = new DVec3();
		CHECK(w.helmSpot(vid, ref spot) && abs(pl.pos.x - spot.x) < 1e-6 && abs(pl.pos.z - spot.z) < 1e-6);
		CHECK(c.helmStatus().StartsWith(sprintf("%.1f m/s", v.speed())) && c.helmStatus().Contains("sails furled"));
		// The tiller turns it.
		double h0 = v.heading();
		c.setScriptHelm(1, 1, false);
		frames(c, 150);
		CHECK(c.helmRudder_ == 1);
		CHECK(abs(v.heading() - h0) > 0.1);
		// Leaving the helm with the keys: you stay aboard, carried along.
		c.setNoInput(false);
		press(c, pc, Act.GetOut);
		CHECK(w.helm() == 0 && lastSaid(c, "You leave the helm") && c.helmRudder_ == 0);
		frames(c, 30);
		CHECK(c.aboard_ == vid);
		c.shutdown();
		removeAll(dir);
	}

	// Animals about: aimed at, one is named; a walk among them runs the wildlife side of the frame.
	static void testWildlife(life.SpeciesLibrary species) {
		var info = new WorldInfo();
		info.name = "Wild";
		info.gen.seed = 2024;
		var w = new SurvivalWorld(g_rules, g_features, info, species);
		w.startNew();
		string dir = tempDir + "/pb_client_wild";
		removeAll(dir);
		SurvivalClient c = makeClient(w, dir, out FakeControls pc, out FakeHost host);
		c.settings_.autosaveMinutes = 0;
		c.setScriptGod(true);
		frames(c, 60);
		CHECK(!c.loading() && w.life() != null && w.life().creatures().Count > 0);
		// Walk towards the nearest animal until it's in reach, then look at it.
		Player pl = w.player();
		bool named = false;
		for (int tries = 0; tries < 400 && !named; ++tries) {
			life.Creature best = null;
			double bd = 1e30;
			foreach (life.Creature cr in w.life().creatures()) {
				if (!cr.alive() || cr.mode == life.Mode.Burrowed) continue;
				double d = hypot(cr.pos.x - pl.pos.x, cr.pos.z - pl.pos.z);
				if (d < bd) { bd = d; best = cr; }
			}
			if (best == null) break;
			DVec3 m = w.life().center(best);
			if (bd > 3.0) {
				// Step most of the way there (on the ground), then let a frame run.
				double k = (bd - 2.5) / bd;
				long cx = (long)floor((pl.pos.x + (m.x - pl.pos.x) * k) / world.kCellM), cz = (long)floor((pl.pos.z + (m.z - pl.pos.z) * k) / world.kCellM);
				pl.pos = ground(w, cx, cz);
				c.walk_.vel = new DVec3();
			}
			aimAt(c, m);
			c.update(kDt);
			if (c.target_.kind == SurvivalClient.TargetKind.Creature && c.target_.creature == best.id) {
				named = true;
				life.SpeciesDef sd = w.life().species().def(best.species);
				CHECK(c.targetText_.Contains(sd.name) || c.targetText_.Contains(lower(sd.name)));
				CHECK(c.targetText_.Contains(sd.enemy() ? "enemy" : "neutral"));
				CHECK(c.animalInFront(cr => true) == best.id);
			}
		}
		CHECK(named);
		// A while among them, walking about.
		c.setScript(true, false);
		for (int i = 0; i < 600; ++i) {
			if (i % 100 == 0) c.setLook((float)(i * 0.7), 0);
			c.update(kDt);
		}
		CHECK(c.lifeTime_ > 15 && !pl.dead);
		c.shutdown();
		removeAll(dir);
	}

	public static void Run() {
		string errors = "";
		g_parts = new PartLibrary();
		g_features = new world.FeatureLibrary();
		g_rules = new Rules();
		if (!g_parts.loadPack("data", ref errors) || !g_features.load("data/world/features.json", ref errors) ||
		    !g_rules.load("data/survival", g_parts, ref errors)) {
			Console.Write("can't load data: " + errors + "\n");
			CHECK(false);
			return;
		}
		testFrame();
		testHelm();
		var species = new life.SpeciesLibrary();
		CHECK(species.load("data/life/species.json", ref errors));
		testWildlife(species);
	}
}
