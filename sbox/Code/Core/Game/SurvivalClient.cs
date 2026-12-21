// src/game/SurvivalGame.hpp/.cpp, less the drawing. Survival mode: you, in first person, in a generated world. Walk,
// gather, dig, craft at workstations, build with the parts you made, and keep yourself fed, watered and warm. The rules
// live in survival.SurvivalWorld; this class is input, camera, physics and what the interface shows (the s&box side,
// Code/Game, draws it and the panels from these fields). What the C++ asked of raylib, ImGui and its renderers goes
// through IControls and IClientHost (Controls.cs).
//
// The parts: this file (state, frame, physics, aim, wildlife), SurvivalClient.Actions.cs (working, using and building)
// and SurvivalClient.Helm.cs (at a vessel's helm).
//
// `world` here is also a method (the test hook world()), so in expressions `World.X` (the alias below) stands for the
// C++'s `world::X`. Type names (`world.Feature f`) are fine as they are.
using static PolyBrick.survival;
using World = PolyBrick.world;

namespace PolyBrick;

public struct SurvivalPaths {
	public string gameRoot = "", worldDir = "", settingsFile = "";
	public SurvivalPaths() {}
}

public sealed partial class SurvivalClient {
	public SurvivalClient(Rules rules, world.FeatureLibrary features, ClientSettings settings, IControls pc, IClientHost host,
	                      string worldDir, SurvivalWorld world) {
		rules_ = rules;
		features_ = features;
		settings_ = settings;
		pc_ = pc;
		host_ = host;
		paths_.worldDir = worldDir;
		world_ = world;
		// The swell, as the water renderer builds it (WaterRenderer::init: the world's seed).
		waves_ = new world.Waves(world_.gen().settings().seed);
		walk_.yaw = world_.player().yaw;
		walk_.pitch = world_.player().pitch;
		say("Welcome to " + world_.info().name + ". Press F1 for controls.");
	}

	public void shutdown() {   // saves and lets go of the mouse
		if (shutDown_) return;
		shutDown_ = true;
		save();
		host_.effectsClear();
		if (host_.cursorHidden()) host_.showCursor(true);
	}

	public bool exitToMenu() => exitToMenu_;
	public bool quitRequested() => quit_;

	// ---- Test hooks ----
	public SurvivalWorld world() => world_;
	public void setLook(float yaw, float pitch) { walk_.yaw = yaw; walk_.pitch = pitch; }
	public void setNoInput(bool v) { noInput_ = v; }  // scripted runs: ignore the real mouse and keyboard
	public void setScript(bool walk, bool work, bool sprint = false) {  // hold W (and Shift) / the left button
		scriptWalk_ = walk;
		scriptWork_ = work;
		scriptSprint_ = sprint;
	}
	public void setScriptBlock(bool on) { scriptBlock_ = on; }  // hold Block
	public void setScriptGod(bool on) { scriptGod_ = on; }      // can't be hurt
	// At a vessel's helm in a scripted run: row (-1..1), the tiller (-1..1) and the sails, held the whole run.
	public void setScriptHelm(float row, float rudder, bool sails) {
		scriptHelm_ = true;
		scriptRow_ = row;
		scriptRudder_ = rudder;
		scriptSails_ = sails;
	}
	public void setPoseOverride(float attack) { poseOverride = attack; }  // animals held mid-attack
	public void openInventory() { showInventory_ = true; }
	public void openStation(uint id) { stationWindow_ = id; }
	public bool loading() => loading_;

	// Where the update's time goes (milliseconds of CPU), summed since the world opened (or since resetPerf). The C++'s
	// drawing figures (draw calls, triangles) are the s&box side's.
	public struct Perf {
		public double frames = 0, updateMs = 0;
		// The update split into its steps.
		public double updTerrainMs = 0, updWaterMs = 0, updTrimMs = 0, updFeaturesMs = 0, updMoveMs = 0, updWorldMs = 0,
		              updLifeMs = 0;
		public double updateWorstMs = 0;  // the slowest single update (since the world opened, not per stretch)
		public Perf() {}
	}
	public Perf perf() => perf_;
	public void resetPerf() { perf_ = new Perf(); statsBase_ = new Perf(); }

	public enum TargetKind { None, Terrain, Part, Station, Feature, Water, Creature, Carcass, Spent, VesselPart }
	public struct Target {
		public TargetKind kind = TargetKind.None;
		public world.CellPos cell;          // terrain
		public Dir face = Dir.PosY;         // terrain
		public PartId part = 0;
		public uint station = 0;
		public world.Feature feature = new world.Feature();
		public uint creature = 0;
		public uint spent = 0;              // an arrow, dart or javelin lying where it landed
		public uint vessel = 0;             // VesselPart: the vessel; `part` is in its scene, `face` and `local` (ticks) in its lattice
		public DVec3 local;
		public double distance = 0;         // metres
		public DVec3 point;                 // metres
		public Target() {}
	}

	public readonly Rules rules_;
	public readonly world.FeatureLibrary features_;
	public readonly ClientSettings settings_;
	public readonly IClientHost host_;
	public SurvivalPaths paths_ = new SurvivalPaths();
	public readonly SurvivalWorld world_;
	public readonly world.Waves waves_;   // the water renderer's swell (water_.waves())
	public float poseOverride = -1;       // creatures_.poseOverride: animals held mid-attack (-1: as they are)

	// Camera and body
	public Walker walk_ = new Walker();   // the body: the same walking as in creative
	public readonly IControls pc_;        // the player's bindings
	public float hurtFlash_ = 0, hitMarker_ = 0, lifeTime_ = 0;
	public float shieldUp_ = 0, shieldJolt_ = 0;  // 0..1: how far the shield is raised; a blow on it
	public bool drawWarned_ = false;              // said why a bow can't draw, until the button is let go
	public bool blockWarned_ = false;             // said why the shield can't go up, until Block is let go
	public bool scriptBlock_ = false, scriptGod_ = false;
	public Perf statsBase_ = new Perf();          // the F3 figures count from here
	public float trimClock_ = 0;
	public DVec3 hurtFrom_;

	// Features near the player, by chunk
	public Dictionary<ulong, List<world.Feature>> featureCache_ = new();
	public float featureRefresh_ = 0;
	public int lookDay_ = -1;                    // the day the loaded features' leaves and fruit are for
	public List<ulong> lookQueue_ = new();       // chunks still to catch up with a new day

	// Aim and work
	public Target target_ = new Target();
	public float work_ = 0, workNeeded_ = 0;
	public string workKey_ = "";
	public string targetText_ = "", targetWhy_ = "", targetHint_ = "";
	public List<world.CellPos> digArea_ = new();  // the cells a dig at the aimed cell would break (outlined)
	public bool tilling_ = false;                 // a hoe in hand over earth: Work tills the plot (digArea_) instead of digging
	public uint targetColour_ = 0xEBFFFFFFu;      // ImU32 of the aim text (IM_COL32: r | g << 8 | b << 16 | a << 24)

	// Building mode
	public bool buildMode_ = false;
	public PartIndex buildPart_ = kNoPart;
	public MaterialIndex buildMaterial_ = 0;
	public HeldGroup held_ = new HeldGroup();
	public PlacementTry ghost_ = new PlacementTry();
	public uint ghostVessel_ = 0;      // the ghost is in this vessel's lattice (0: the world's)
	public int leadCycle_ = 0;
	public int stationRot_ = 0;

	// Interface
	public bool hideHud_ = false;  // General > Hide the interface
	public bool showInventory_ = false, showHelp_ = false, showStats_ = false, paused_ = false, showSettings_ = false,
	            settingsChanged_ = false;
	public uint stationWindow_ = 0;
	public uint petWindow_ = 0;        // the card of one of your animals
	public string petName_ = "";
	public bool petRelease_ = false;   // asking: set it free?
	public int heldSlot_ = -1;         // inventory slot picked up for moving
	public int partMaterialTab_ = 0;
	public string partSearch_ = "";
	public struct Message {
		public string text = "";
		public float age = 0;
		public bool bad = false;
		public Message() {}
		public Message(string text, float age, bool bad) { this.text = text; this.age = age; this.bad = bad; }
	}
	public List<Message> messages_ = new();  // (a deque: oldest first)

	public bool loading_ = true;
	public float loadTime_ = 0;
	public float autosave_ = 0;
	public bool exitToMenu_ = false, quit_ = false, noInput_ = false, shutDown_ = false, scriptWalk_ = false, scriptWork_ = false,
	            scriptSprint_ = false;
	public float frameTime_ = 0;
	public Perf perf_ = new Perf();
	// Running slowly: a hint about the quality setting, once.
	public float slowTime_ = 0, slowWatch_ = 0;
	public bool slowHinted_ = false;

	// Vessels
	public uint aboard_ = 0;           // the vessel you stand on (or in), carried along with it
	public bool scriptHelm_ = false, scriptSails_ = false;
	public float scriptRow_ = 0, scriptRudder_ = 0;
	public float helmRudder_ = 0;      // the tiller, easing towards where the keys put it
	public float oarPhase_ = 0;        // the oars' stroke, for drawing

	// For the interface: "06:30" for a time of day (0..1), and a name with its first letter small.
	public static string clockText(float tod) => ClientL.clock(tod);
	public static string lowerFirstText(string s) => ClientL.lowerFirst(s);

	// ---- Saving ----

	public bool save() {
		string err = "";
		return save(ref err);
	}
	public bool save(ref string error) {  // the world, to its folder
		world_.player().yaw = walk_.yaw;
		world_.player().pitch = walk_.pitch;
		string err = "";
		bool ok = world_.save(paths_.worldDir, ref err);
		if (!ok) say("Couldn't save the world: " + err, true);
		error = err;
		return ok;
	}

	public void setTimeOfDay(float t) {
		double day = floor(world_.time() / world_.daySeconds());
		world_.setTime((day + t) * world_.daySeconds());
	}

	public void say(string s, bool bad = false) {
		if (empty(s)) return;
		messages_.Add(new Message(s, 0, bad));
		while (messages_.Count > 6) messages_.RemoveAt(0);
	}

	// ---- Camera ----

	public DVec3 eye() {
		DVec3 p = world_.player().pos;
		// (The C++ copies the walker to put it at the player's feet; here it's moved there and back.)
		DVec3 was = walk_.pos;
		walk_.pos = p;
		DVec3 e = walk_.eye(settings_.headBob);
		walk_.pos = was;
		return e;
	}

	public DVec3 forward() => walk_.forward();

	// ---- Physics ----

	// Inside a vessel's hull the sea doesn't reach you, though you're below its level.
	public bool inWater(DVec3 p) => world_.waterAt(p) && world_.vesselUnder(p, 3.0) == 0;

	public bool solidBox(DVec3 lo, DVec3 hi) {
		double top = 0;
		return solidBox(lo, hi, ref top);
	}
	public bool solidBox(DVec3 lo, DVec3 hi, ref double topOut) {
		bool hit = false;
		double top = -1e9;
		void note(double t) {
			hit = true;
			top = max(top, t);
		}
		world.Terrain t = world_.terrain();
		long x0 = (long)floor(lo.x / ClientL.kCellM), x1 = (long)floor((hi.x - 1e-6) / ClientL.kCellM);
		long y0 = (long)floor(lo.y / kPlateM), y1 = (long)floor((hi.y - 1e-6) / kPlateM);
		long z0 = (long)floor(lo.z / ClientL.kCellM), z1 = (long)floor((hi.z - 1e-6) / ClientL.kCellM);
		for (long x = x0; x <= x1; ++x)
			for (long z = z0; z <= z1; ++z)
				for (long y = y0; y <= y1; ++y)
					if (t.solid(x, y, z)) note((y + 1) * kPlateM);
		// Parts and stations, as boxes in ticks.
		var box = new TickBox(new IVec3((long)floor(lo.x / kTickM), (long)floor(lo.y / kTickM), (long)floor(lo.z / kTickM)),
		                      new IVec3((long)ceil(hi.x / kTickM), (long)ceil(hi.y / kTickM), (long)ceil(hi.z / kTickM)));
		static bool overlaps(TickBox a, TickBox b) =>
			a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z && b.min.z < a.max.z;
		foreach (PartInstance p in world_.scene().parts()) {
			TickBox b = world_.scene().worldBounds(p);
			if (overlaps(b, box)) note(b.max.y * kTickM);
		}
		foreach (Station s in world_.stations()) {
			if (s.vessel != 0) continue;  // aboard a vessel: with its hull, below
			world.CellPos slo = new world.CellPos(), shi = new world.CellPos();
			world_.stationBox(s.def, s.cell, s.rot, ref slo, ref shi);
			var b = new TickBox(new IVec3(slo.x * kTicksPerStud, slo.y * kTicksPerPlate, slo.z * kTicksPerStud),
			                    new IVec3(shi.x * kTicksPerStud, shi.y * kTicksPerPlate, shi.z * kTicksPerStud));
			if (overlaps(b, box)) note(b.max.y * kTickM);
		}
		// Tree trunks and rocks (features with a solid radius).
		long cx = (long)floor(lo.x / ClientL.kChunkM), cz = (long)floor(lo.z / ClientL.kChunkM);
		for (long dx = -1; dx <= 1; ++dx)
			for (long dz = -1; dz <= 1; ++dz) {
				if (!featureCache_.TryGetValue(World.chunkKey(cx + dx, cz + dz), out List<world.Feature> list)) continue;
				foreach (world.Feature f in list) {
					world.FeatureDef d = features_.def(f.def);
					if (d.radius <= 0) continue;
					double r = d.radius * f.scale * (d.height < 2.0f ? 0.8 : 1.0);
					double h = d.height < 2.0f ? d.height * f.scale : 3.0;  // trunks: you walk under the leaves
					if (f.x + r > lo.x && f.x - r < hi.x && f.z + r > lo.z && f.z - r < hi.z && f.y + h > lo.y && f.y < hi.y)
						note(f.y + h);
				}
			}
		// Vessels' hulls and what stands on their decks.
		double vt = 0;
		if (world_.vesselSolid(lo, hi, ref vt)) note(vt);
		topOut = top;
		return hit;
	}

	void updateLook(float dt) {
		if (noInput_) return;
		(float x, float y) d = host_.mouseDelta();
		walk_.look(d.x, d.y, settings_.mouseSensitivity, settings_.invertY);
	}

	void updateMovement(float dt) {
		Player pl = world_.player();
		ref DVec3 p = ref pl.pos;
		if (world_.helm() != 0) {
			updateHelm(dt);
			return;
		}
		bool input = !noInput_ && !paused_ && !showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !pc_.bindingInProgress();
		if (buildMode_) pc_.setGroups(ActionGroup.OnFoot, ActionGroup.Building);
		else pc_.setGroups(ActionGroup.OnFoot);
		var @in = new WalkInput();
		if (input) @in = pc_.walk();
		else pc_.resetToggles();
		if (scriptWalk_) @in.forward = 1;
		if (scriptSprint_) @in.sprint = true;
		walk_.canSprint = pl.needs.stamina > 1 && !pl.blocking;
		walk_.speedScale = world_.speedScale();
		walk_.pos = p;
		// The water here: the swell lifts and drops a swimmer, and rivers carry them downstream. Not in a boat.
		{
			world.WaterPoint w = World.waterPoint(world_.terrain(), p.x, p.z);
			bool afloat = aboard_ != 0;
			walk_.waterSurface = w.water && !afloat ? waves_.height(p.x, p.z, world_.time(), w.scale) - 0.03 : double.NaN;
			walk_.drift = afloat ? new DVec3() : new DVec3(w.flowX, 0, w.flowZ);
		}
		bool jumped = walk_.step(@in, dt, (DVec3 lo, DVec3 hi, ref double top) => solidBox(lo, hi, ref top), q => inWater(q));
		p = walk_.pos;
		if (jumped) pl.needs.stamina = max(0.0f, pl.needs.stamina - 2.0f);
		// On (or in) a vessel: it carries you along (update()).
		aboard_ = world_.vesselUnder(p, walk_.grounded ? 0.4 : 2.5);
		// Stay inside the world: a finite one is ringed by ocean anyway; an infinite one has a border 50,000 km out.
		double lim = world_.gen().halfCells() * ClientL.kCellM;
		p.x = clamp(p.x, -lim, lim);
		p.z = clamp(p.z, -lim, lim);
		if (p.y < -60) {  // fell through somewhere impossible: put back on top
			long x = (long)floor(p.x / ClientL.kCellM), z = (long)floor(p.z / ClientL.kCellM);
			p.y = world_.terrain().surfaceY(x, z) * kPlateM + 0.1;
			walk_.vel = new DVec3();
		}
	}

	// ---- Features near the player ----

	public float natureDistance() => min(settings_.terrainDistance, 240.0f);  // metres: trees and rocks are drawn this far

	void updateFeatures() {
		DVec3 p = world_.player().pos;
		long ccx = (long)floor(p.x / ClientL.kChunkM), ccz = (long)floor(p.z / ClientL.kChunkM);
		int R = (int)ceil(natureDistance() / ClientL.kChunkM);
		// Re-read the ring around the player now and then: harvested things grow back.
		featureRefresh_ += frameTime_;
		if (featureRefresh_ > 5) {
			featureRefresh_ = 0;
			for (long dx = -2; dx <= 2; ++dx)
				for (long dz = -2; dz <= 2; ++dz) featureCache_.Remove(World.chunkKey(ccx + dx, ccz + dz));
		}
		// Fill in missing chunks, nearest first, within a slice of the frame (a chunk takes a fifth of a millisecond or so).
		double until = host_.nowMs() + (loading_ ? 40.0 : 1.5);
		bool more = true;
		for (int r = 0; r <= R && more; ++r)
			for (long dx = -r; dx <= r && more; ++dx)
				for (long dz = -r; dz <= r && more; ++dz) {
					if (max(llabs(dx), llabs(dz)) != r) continue;
					ulong key = World.chunkKey(ccx + dx, ccz + dz);
					if (featureCache_.ContainsKey(key)) continue;
					var fs = new List<world.Feature>();
					world_.standingFeatures(ccx + dx, ccz + dz, fs);
					featureCache_[key] = fs;
					more = host_.nowMs() < until;
				}
		var far = new List<ulong>();
		foreach (ulong k in featureCache_.Keys) {
			long cx = (int)(uint)(k >> 32), cz = (int)(uint)k;
			if (llabs(cx - ccx) > R + 2 || llabs(cz - ccz) > R + 2) far.Add(k);
		}
		foreach (ulong k in far) featureCache_.Remove(k);
		// A new day: the leaves and fruit of what's already loaded catch up, a few chunks a frame, nearest last (so the
		// ones about you change first: the queue is taken from the back).
		int today = world_.calendar().day;
		if (today != lookDay_) {
			lookDay_ = today;
			lookQueue_.Clear();
			foreach (ulong key in featureCache_.Keys) lookQueue_.Add(key);
			long d(ulong k) {
				long cx = (int)(uint)(k >> 32), cz = (int)(uint)k;
				return max(llabs(cx - ccx), llabs(cz - ccz));
			}
			sort(lookQueue_, (a, b) => d(a) > d(b));
		}
		for (int n = 0; n < 16 && lookQueue_.Count != 0; ++n) {
			ulong key = lookQueue_[^1];
			lookQueue_.RemoveAt(lookQueue_.Count - 1);
			if (featureCache_.TryGetValue(key, out List<world.Feature> list))
				for (int i = 0; i < list.Count; ++i) {
					world.Feature f = list[i];
					world_.seasonLook(ref f);
					list[i] = f;
				}
		}
	}

	// ---- Aim ----

	void updateTarget() {
		target_ = new Target();
		DVec3 o = eye(), d = forward();
		double reach = SurvivalWorld.kReach;
		double best = reach;

		// Terrain.
		{
			double t = 0;
			Dir face = Dir.PosY;
			world.CellPos c = new world.CellPos();
			if (world_.terrain().raycastCell(new DVec3(o.x / kTickM, o.y / kTickM, o.z / kTickM), d, reach / kTickM, ref t, ref face, ref c) &&
			    t * kTickM < best) {
				best = t * kTickM;
				target_.kind = TargetKind.Terrain;
				target_.cell = c;
				target_.face = face;
			}
		}
		// Parts.
		{
			var hit = new RayHit();
			if (world_.scene().raycast(new DVec3(o.x / kTickM, o.y / kTickM, o.z / kTickM), d, ref hit, null, best / kTickM) && hit.part != kGround &&
			    hit.t * kTickM < best) {
				best = hit.t * kTickM;
				target_.kind = TargetKind.Part;
				target_.part = hit.part;
				target_.face = hit.face;
			}
		}
		// Vessels' parts.
		{
			uint vid = 0;
			var hit = new RayHit();
			if (world_.raycastVessel(o, d, best, ref vid, ref hit) && hit.t < best) {
				best = hit.t;
				target_.kind = TargetKind.VesselPart;
				target_.vessel = vid;
				target_.part = hit.part;
				target_.face = hit.face;
				target_.local = hit.point;
			}
		}
		// Stations.
		{
			uint id = 0;
			double t = 0;
			if (world_.raycastStation(o, d, reach, ref id, ref t) && t < best) {
				best = t;
				target_.kind = TargetKind.Station;
				target_.station = id;
			}
		}
		// Features (as boxes).
		long cx = (long)floor(o.x / ClientL.kChunkM), cz = (long)floor(o.z / ClientL.kChunkM);
		for (long dx = -1; dx <= 1; ++dx)
			for (long dz = -1; dz <= 1; ++dz) {
				if (!featureCache_.TryGetValue(World.chunkKey(cx + dx, cz + dz), out List<world.Feature> list)) continue;
				foreach (world.Feature f in list) {
					world.FeatureDef def = features_.def(f.def);
					double r = max(0.3, (double)def.radius) * f.scale * (def.height > 2 ? 1.0 : 1.2);
					double h = max(0.25, (double)def.height * f.scale);
					double t = 0;
					if (ClientL.rayAabb(o, d, new DVec3(f.x - r, f.y, f.z - r), new DVec3(f.x + r, f.y + h, f.z + r), ref t) && t < best) {
						best = t;
						target_.kind = TargetKind.Feature;
						target_.feature = f;
					}
				}
			}
		// Animals, alive or dead.
		life.Ecosystem eco = world_.life();
		if (eco != null) {
			uint id = 0;
			double t = 0;
			if (eco.raycast(o, d, best, true, ref id, ref t) && t < best) {
				life.Creature c = eco.find(id);
				best = t;
				target_.kind = c != null && c.alive() ? TargetKind.Creature : TargetKind.Carcass;
				target_.creature = id;
			}
		}
		// Spent arrows, darts and javelins: picked out generously, since they are thin.
		{
			double t = 0;
			uint id = world_.raycastProjectile(o, d, min(best + 0.3, reach), ref t);
			if (id != 0) {
				best = min(best, t);
				target_.kind = TargetKind.Spent;
				target_.spent = id;
			}
		}
		// Water, if nothing solid is nearer.
		for (double t = 0.2; t < best; t += 0.15) {
			var q = new DVec3(o.x + d.x * t, o.y + d.y * t, o.z + d.z * t);
			if (inWater(q)) {
				best = t;
				target_.kind = TargetKind.Water;
				break;
			}
		}
		target_.distance = best;
		target_.point = new DVec3(o.x + d.x * best, o.y + d.y * best, o.z + d.z * best);
	}

	// ---- Frame ----

	public void update(float dt) {
		double t0 = host_.nowMs();
		try {
			frameTime_ = dt;
			if (scriptGod_) {
				world_.player().needs.health = 100;
				world_.player().dead = false;
			}
			for (int i = 0; i < messages_.Count; ++i) {
				Message m = messages_[i];
				m.age += dt;
				messages_[i] = m;
			}
			while (messages_.Count != 0 && messages_[0].age > settings_.messageSeconds) messages_.RemoveAt(0);

			// Each step's share of the update, for the stats.
			double lap = t0;
			void split(ref double @out) {
				double t = host_.nowMs();
				@out += t - lap;
				lap = t;
			}
			// (placeOrigin is the s&box side's: it draws relative to the eye.)
			host_.terrainUpdate(eye(), settings_.terrainDistance, natureDistance(), world_.snowYear());
			split(ref perf_.updTerrainMs);
			host_.waterUpdate(eye(), settings_.terrainDistance, dt, loading_);
			split(ref perf_.updWaterMs);
			// Keep only the generated ground within the render distance (or where animals still roam, if that's further) in
			// memory, so exploring a big world doesn't keep every chunk you've passed.
			trimClock_ += dt;
			if (trimClock_ > 2) {
				trimClock_ = 0;
				DVec3 p = world_.player().pos;
				int keep = (int)ceil(max((double)settings_.terrainDistance, 180.0) / ClientL.kChunkM) + 3;
				world_.terrain().trimCache((long)floor(p.x / ClientL.kChunkM), (long)floor(p.z / ClientL.kChunkM), keep);
			}
			split(ref perf_.updTrimMs);
			updateFeatures();
			split(ref perf_.updFeaturesMs);

			if (loading_) {
				loadTime_ += dt;
				// Wait for the ground under the player (and a little around) before letting physics run.
				if (host_.terrainReadyAround(eye(), 2) || loadTime_ > 20) {
					loading_ = false;
					DVec3 p = world_.player().pos;
					// Not inside the ground (a build or a dig may have changed the spot since the last save).
					if (world_.vesselUnder(p) == 0 &&
					    solidBox(new DVec3(p.x - ClientL.kHalfW, p.y, p.z - ClientL.kHalfW), new DVec3(p.x + ClientL.kHalfW, p.y + ClientL.kHeight, p.z + ClientL.kHalfW))) {
						long x = (long)floor(p.x / ClientL.kCellM), z = (long)floor(p.z / ClientL.kCellM);
						world_.player().pos.y = world_.terrain().surfaceY(x, z) * kPlateM + 0.05;
					}
				}
				return;
			}

			Player pl = world_.player();
			bool uiOpen = paused_ || showInventory_ || stationWindow_ != 0 || petWindow_ != 0 || pl.dead || showSettings_;
			if (!noInput_) {
				if (uiOpen && host_.cursorHidden()) host_.showCursor(true);
				if (!uiOpen && !host_.cursorHidden() && host_.windowFocused()) host_.showCursor(false);
			}

			if (!noInput_) {
				if (buildMode_) pc_.setGroups(ActionGroup.OnFoot, ActionGroup.Building);
				else pc_.setGroups(ActionGroup.OnFoot);
				// Not while typing in a box or choosing a key in Settings.
				bool keys = !pc_.bindingInProgress() && !host_.typing();
				if (keys && pc_.pressed(Act.Pause)) {
					if (showSettings_) showSettings_ = false;
					else if (stationWindow_ != 0) stationWindow_ = 0;
					else if (petWindow_ != 0) petWindow_ = 0;
					else if (showInventory_) showInventory_ = false;
					else if (buildMode_) buildMode_ = false;
					else paused_ = !paused_;
				}
				if (keys && !paused_ && !pl.dead && pc_.pressed(Act.Inventory)) {
					showInventory_ = !showInventory_;
					stationWindow_ = 0;
					petWindow_ = 0;
				}
				if (keys && pc_.pressed(Act.Help)) showHelp_ = !showHelp_;
				if (keys && pc_.pressed(Act.Stats)) showStats_ = !showStats_;
				if (keys && pc_.pressed(Act.HideHud)) hideHud_ = !hideHud_;
				// Switching to another window pauses (Settings > Gameplay).
				if (settings_.pauseWhenUnfocused && !host_.windowFocused() && !paused_ && !pl.dead) paused_ = true;
				if (keys && pc_.pressed(Act.Screenshot)) {
					string path = host_.screenshot();
					if (!empty(path)) say("Screenshot saved to " + path);
				}
			}

			if (paused_) return;  // the world stands still while paused

			// Struggling (under 24 fps for most of half a minute): suggest a lower quality, once a session.
			if (!noInput_ && !slowHinted_) {
				slowWatch_ += dt;
				if (dt > 1.0f / 24) slowTime_ += dt;
				if (slowWatch_ > 30) {
					if (slowTime_ > 20 && (settings_.renderScale > 0.7f || settings_.terrainDistance > 130)) {
						say("Running slowly? Try Settings > Graphics > Graphics quality: Medium or Low.");
						slowHinted_ = true;
					}
					slowWatch_ = slowTime_ = 0;
				}
			}
			if (!uiOpen) updateLook(dt);
			updateMovement(dt);
			updateTarget();
			updateActions(dt);
			if (stationWindow_ != 0) {
				Station s = world_.station(stationWindow_);
				if (s == null) stationWindow_ = 0;
			}

			var act = new Activity();
			act.sprinting = walk_.sprinting && (abs(walk_.vel.x) + abs(walk_.vel.z) > 1);
			act.working = work_ > 0;
			act.swimming = walk_.swimming;
			act.sneaking = walk_.sneaking;
			act.aboard = aboard_;
			bool wasDead = pl.dead;
			// Where you stand on the vessel you're aboard, so it carries you (and turns you) as it moves.
			DVec3 rideLocal = new DVec3();
			double rideHeading = 0;
			{
				Vessel v = world_.vessel(aboard_);
				if (v != null) {
					rideLocal = v.toLocal(pl.pos);
					rideHeading = v.heading();
				}
			}
			split(ref perf_.updMoveMs);
			world_.tick(dt, act);
			{
				Vessel v = world_.vessel(aboard_);
				if (v != null) {
					DVec3 feet = v.toWorld(rideLocal);
					if (world_.helm() == aboard_) world_.helmSpot(aboard_, ref feet);
					pl.pos = feet;
					double turn = v.heading() - rideHeading;
					if (turn > 3.14159265358979) turn -= 2 * 3.14159265358979;
					if (turn < -3.14159265358979) turn += 2 * 3.14159265358979;
					walk_.yaw += (float)turn;
				}
			}
			split(ref perf_.updWorldMs);
			updateLife(dt);
			split(ref perf_.updLifeMs);
			if (pl.dead && !wasDead) {
				work_ = 0;
				say(empty(pl.killedBy) ? "You died." : ClientL.killedText(pl.killedBy), true);
			}

			if (settings_.autosaveMinutes > 0) {
				autosave_ += dt;
				if (autosave_ > settings_.autosaveMinutes * 60.0f) {
					autosave_ = 0;
					if (save()) say("Saved");
				}
			}
		} finally {
			double t = host_.nowMs() - t0;
			perf_.updateMs += t;
			perf_.updateWorstMs = max(perf_.updateWorstMs, t);
		}
	}

	// ---- Wildlife: blows, notices and the hit effects ----

	void updateLife(float dt) {
		lifeTime_ += dt;
		hurtFlash_ = max(0.0f, hurtFlash_ - dt);
		hitMarker_ = max(0.0f, hitMarker_ - dt);
		// The shield comes up quickly and goes down a little slower; a blow on it jolts it.
		shieldUp_ += ((world_.player().blocking ? 1.0f : 0.0f) - shieldUp_) * min(1.0f, dt * (world_.player().blocking ? 14.0f : 8.0f));
		shieldJolt_ = max(0.0f, shieldJolt_ - dt * 4);
		life.Ecosystem eco = world_.life();
		if (eco == null) return;
		DVec3 me = world_.player().pos;
		bool near(DVec3 p, double r) {
			double dx = p.x - me.x, dz = p.z - me.z;
			return dx * dx + dz * dz < r * r;
		}
		foreach (life.HitEvent h in world_.takeHits()) {
			if (h.victim == life.kPlayer) {
				// Thrown back (and up: an elephant's tusks, a horse's hooves).
				if (!world_.player().dead && !walk_.flying) {
					walk_.vel.x += h.knock.x;
					walk_.vel.z += h.knock.z;
					if (h.knock.y > 0) walk_.vel.y = max(walk_.vel.y, h.knock.y);
				}
				if (h.blocked) shieldJolt_ = 1;
				if (h.blocked && h.damage < 0.5f) continue;  // all of it on the shield: no flash
				hurtFlash_ = 0.6f;
				life.Creature a = eco.find(h.attacker);
				if (a != null) hurtFrom_ = a.pos;
				continue;
			}
			if (h.victimSpecies == life.kNoSpecies || !near(h.point, 60)) continue;
			life.SpeciesDef sd = eco.species().def(h.victimSpecies);
			byte[] body = { sd.color[0], sd.color[1], sd.color[2] };
			byte[] b = { sd.blood[0], sd.blood[1], sd.blood[2] };
			host_.hitEffect(h, body, b, settings_.bloodEffects);
		}
		foreach (life.Notice n in world_.takeNotices()) {
			life.Creature c = eco.find(n.creature);
			if (c == null || near(c.pos, 50) || n.always) say(n.text, true);
		}
		world.Terrain terrain = world_.terrain();
		host_.effectsUpdate(dt, (x, z) => terrain.surfaceY((long)floor(x / ClientL.kCellM), (long)floor(z / ClientL.kCellM)) * kPlateM);
	}
}

// The C++'s anonymous namespace, shared by the client's files.
static class ClientL {
	public const double kCellM = world.kCellM;
	public const double kHalfW = Walker.kHalfWidth, kHeight = Walker.kHeight;
	public const double kChunkM = world.kChunkCells * world.kCellM;

	public static uint IM_COL32(uint r, uint g, uint b, uint a) => r | (g << 8) | (b << 16) | (a << 24);

	public static float smooth(float a, float b, float x) {
		float t = clamp((x - a) / (b - a), 0.0f, 1.0f);
		return t * t * (3 - 2 * t);
	}

	public static bool rayAabb(DVec3 o, DVec3 d, DVec3 lo, DVec3 hi, ref double t) {
		double t0 = 0, t1 = 1e300;
		double[] O = { o.x, o.y, o.z }, D = { d.x, d.y, d.z }, L = { lo.x, lo.y, lo.z }, H = { hi.x, hi.y, hi.z };
		for (int k = 0; k < 3; ++k) {
			if (abs(D[k]) < 1e-12) {
				if (O[k] < L[k] || O[k] > H[k]) return false;
				continue;
			}
			double a = (L[k] - O[k]) / D[k], b = (H[k] - O[k]) / D[k];
			if (a > b) swap(ref a, ref b);
			t0 = max(t0, a);
			t1 = min(t1, b);
			if (t0 > t1) return false;
		}
		t = t0;
		return true;
	}

	public static IVec3 dirVec(Dir d) {
		switch (d) {
			case Dir.PosX: return new IVec3(1, 0, 0);
			case Dir.NegX: return new IVec3(-1, 0, 0);
			case Dir.PosY: return new IVec3(0, 1, 0);
			case Dir.NegY: return new IVec3(0, -1, 0);
			case Dir.PosZ: return new IVec3(0, 0, 1);
			default: return new IVec3(0, 0, -1);
		}
	}

	public static string lowerFirst(string s) {
		if (!empty(s) && s[0] >= 'A' && s[0] <= 'Z') s = (char)(s[0] - 'A' + 'a') + s.Substring(1);
		return s;
	}

	// "Bear" -> "You were killed by a bear."
	public static string killedText(string by) {
		if (empty(by)) return "";
		if (by == "venom") return "Venom killed you.";
		if (by == "an animal") return "You were killed by an animal.";
		string n = lowerFirst(by);
		bool vowel = "aeiou".IndexOf(n[0]) >= 0;
		return "You were killed by " + (vowel ? "an " : "a ") + n + ".";
	}

	public static string clock(float tod) {
		int mins = (int)(tod * 24 * 60) % (24 * 60);
		return sprintf("%02d:%02d", mins / 60, mins % 60);
	}
}
