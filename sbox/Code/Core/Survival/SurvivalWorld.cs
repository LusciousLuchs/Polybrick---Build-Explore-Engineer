// src/survival/SurvivalWorld.hpp and .cpp: a survival world: terrain, natural features, the player's builds,
// workstations, the player, and time. Every change a player can make is an action here that checks the rules and says
// why it was refused, so the game client (and, later, a server) can't step outside them. No rendering, no input.
//
// Units: player positions in metres (feet at y); terrain cells as in world.Terrain; parts in ticks.
//
// One class over several files, as the C++ is: SurvivalWorld.cs (this, with SurvivalWorld.cpp), Farming.cs,
// SurvivalSave.cs and SurvivalVessels.cs.
//
// C# notes:
// - `life()` is a method here, so inside the class `life.X` in an expression means the method: those files write
//   `Life.X` (the alias below) where C++ wrote `life::X` in an expression. Type names (`life.Clock c`) are fine as they are.
// - The same goes for parameters named like a method (`vessel`, `station`): call `this.vessel(id)` then.
// - Optional pointer outs are overloads with `ref`; `const X*` returns are X or null; `std::deque<Job>` is List<Job>.
using Life = PolyBrick.life;

namespace PolyBrick;

public static partial class survival {
	public sealed partial class SurvivalWorld {
		public const float kReach = 5.0f;       // metres: how far you can work
		public const double kSafeRadius = 50;   // metres round the spawn point where enemies leave you alone
		public double safeRadius = kSafeRadius; // (tests that need a bear at the spawn turn it off)
		public bool freezeLife = false;         // scripted pictures: animals hold still where they were put
		public const float kPlayerWidth = 0.6f, kPlayerHeight = 1.8f;
		public const int kMaxQueue = 8;

		// Without a species library the world has no animals.
		public SurvivalWorld(Rules rules, world.FeatureLibrary features, WorldInfo info, life.SpeciesLibrary species = null) {
			rules_ = rules;
			features_ = features;
			info_ = info;
			gen_ = new world.WorldGen(info_.gen, features_);
			terrain_ = new world.Terrain(gen_);
			ground_ = new WorldGround(this);
			scene_ = new Scene(rules.parts());
			waves_ = new world.Waves(gen_.settings().seed);
			vesselWorld_ = new VesselWorld(this);
			habitat_ = new WorldHabitat(this);
			info_.dayMinutes = G.clamp(info_.dayMinutes, 4.0f, 240.0f);
			info_.seasonDays = clampSeasonDays(info_.seasonDays);
			scene_.setGround(ground_);
			player_.inv.setRules(rules_);
			// Each crop's growth stages, as feature defs.
			foreach (CropDef c in rules_.crops()) {
				var st = new ushort[4];
				for (int i = 0; i < 4; ++i) {
					int d = features_.find(c.stages[i]);
					st[i] = (ushort)(d < 0 ? 0 : d);
				}
				cropDefs_.Add(st);
			}
			if (species != null && species.size() > 0) {
				life_ = new life.Ecosystem(species);
				life_.setSeed(info_.gen.seed);
			}
			terrain_.setIceYear(snowYear());
		}

		public Rules rules() => rules_;
		public world.FeatureLibrary featureLibrary() => features_;
		public WorldInfo info() => info_;
		public world.WorldGen gen() => gen_;
		public world.Terrain terrain() => terrain_;
		public Scene scene() => scene_;
		public Player player() => player_;
		public List<Station> stations() => stations_;

		// ---- Time and climate ----
		public double time() => time_;                      // seconds since the world began
		public void setTime(double t) {
			time_ = t;
			terrain_.setIceYear(snowYear());
		}
		public double daySeconds() => (double)info_.dayMinutes * 60.0;
		public double snowYear() => calendar().dayFraction;  // the day whose snow lies (world/Climate.hpp)

		// ---- Terrain ----
		// Digging. With a tool (a shovel, a pick, an axe on ice) one dig breaks a patch up to kDigSpan x kDigSpan across
		// the face you aim at, one cell deep: the aimed cell and those round it that the same tool digs, that are open on
		// that side and that nothing stands on. By hand, or with `one` (sneaking), just the aimed cell. The time, the
		// tiredness and the wear on the tool grow with the square root of the cells: a full 5x5 costs five single digs.
		public const int kDigSpan = 5;
		// Just the one cell.
		public Result canDig(world.CellPos c) => canDig(c, Dir.PosY, true);
		public Result canDig(world.CellPos c, ref float seconds) => canDig(c, Dir.PosY, true, ref seconds);
		public Result dig(world.CellPos c) => dig(c, Dir.PosY, true);

		// ---- Skills ----
		public int skillLevel(Skill s) => survival.skillLevel(player_.skills[(int)s]);
		public float skillXp(Skill s) => player_.skills[(int)s];
		public float skillFraction(Skill s) => (float)skillLevel(s) / (float)kSkillMax;  // 0..1
		// How each skill tells: Mining digs quicker (up to kMiningSpeed more), Farming grows crops a little quicker and
		// reaps more (kFarmingYield) with less taken from the earth, Husbandry tames with fewer feeds (kHusbandryFeeds
		// fewer), Crafting works through hand and station jobs quicker (kCraftingSpeed), Survival gets more from wild
		// plants (kSurvivalDrops) and dries and salts quicker in the sun (kSurvivalSun).
		public const float kMiningSpeed = 0.3f, kFarmingYield = 0.3f, kFarmingGrowth = 0.15f, kHusbandryFeeds = 0.3f,
		                   kCraftingSpeed = 0.25f, kSurvivalDrops = 0.3f, kSurvivalSun = 0.25f;

		// ---- Farming (Farming.cs) ----
		public const int kPlotSpan = 2;
		public const int kPlotWaterCells = 13;    // water this close (and no higher than kPlotWaterRise) keeps a plot wet
		public const int kPlotWaterRise = 4;      // plates above sea level, at most
		public const int kDryDaysToDie = 3;
		public const int kOverripeDays = 4;       // ripe this long and the yield halves ...
		public const int kRotDays = 10;           // ... this long and it's dead (a perennial's fruit drops)
		public const int kBlossomDays = 12;       // a freezing night this close before a late-frost crop's season takes it
		public const float kTillSeconds = 3.0f;   // one plot with a tier-0 hoe
		public const float kReapSeconds = 2.5f;
		public const float kCompostFertility = 25;  // what one compost adds to a plot's fertility
		public StdHashMap<ulong, Plot> plots() => plots_;

		// ---- Stations ----
		public const float kSunSpeedMin = 0.2f, kSunSpeedMax = 2.0f;

		// ---- Food and storage (survival/Spoilage.hpp) ----
		public const float kSunWarmC = 8;
		public const float kCatchUpSeconds = 10;        // containers catch up this often while the world runs
		public const double kCellarDepthM = 1.0;        // its middle this far below the ground ...
		public const double kCellarCoverM = 1.0;        // ... and this much earth or bricks over it: a proper cellar

		// ---- Vessels (SurvivalVessels.cs) ----
		public const int kMaxVesselParts = 6000;
		public const double kMaxVesselM = 80;           // metres across, at most
		public const double kVesselActiveM = 320;       // vessels further than this from you wait where they are
		public const double kCrewKg = 80;               // you, pressing on a deck
		public List<Vessel> vessels() => vessels_;
		public uint helm() => helm_;
		public DVec3 wind() => windAt(time_);
		public world.Waves waves() => waves_;

		// ---- Wildlife ----
		public life.Ecosystem life() => life_;
		public life.Habitat habitat() => habitat_;  // the world as the animals see it
		public void cancelDraw() { player_.draw = -1; }
		public List<Projectile> projectiles() => projectiles_;
		public const float kGravity = 9.8f;
		public const float kPickupRange = 1.6f;          // metres: walk this close to a spent arrow to pick it up
		public const float kLandedSeconds = 300;         // spent arrows lie this long
		public const float kFeedReach = 3.5f;   // metres from you to its middle
		public const float kHusbandryYield = 0.5f;
		// ---- What you wear ----
		public ItemStack worn(WornSlot s) => player_.worn[(int)s];
		public const float kMaxProtection = 0.85f;

		// The ground parts stand on: terrain plus stations (solid, no studs).
		public Ground ground() => ground_;

		// ---- Private ----
		float wearAmount() => difficultyRules(info_.difficulty).toolWear;

		// What stands in or on cells lo..hi (inclusive), gathered once so many cells can be checked against it.
		sealed class Blockers {
			public List<TickBox> parts = new();
			public List<world.Feature> features = new();
		}

		readonly Rules rules_;
		readonly world.FeatureLibrary features_;
		WorldInfo info_;
		readonly world.WorldGen gen_;
		readonly world.Terrain terrain_;
		readonly WorldGround ground_;
		readonly Scene scene_;
		Player player_ = new Player();
		List<Station> stations_ = new();
		uint nextStation_ = 1;
		readonly world.Waves waves_;
		List<Vessel> vessels_ = new();
		uint nextVessel_ = 1;
		uint helm_ = 0;            // the vessel whose helm you hold
		uint aboard_ = 0;          // the vessel you stand on (from the client)
		readonly VesselWorld vesselWorld_;
		readonly world.Feature[] foundFeatures_ = arrayOf(8, () => new world.Feature());  // findFeature's last answers
		int foundNext_ = 0, foundCount_ = 0;
		StdHashMap<ulong, double> harvested_ = new(StdHash.of);  // feature id -> time it was harvested
		StdHashMap<ulong, Plot> plots_ = new(StdHash.of);        // by plotKey
		List<ushort[]> cropDefs_ = new();                         // each crop's stage feature defs (by CropIndex)
		double time_ = 0;
		ulong rolls_ = 0;                                         // harvest counter, for drop rolls
		life.Ecosystem life_;                                     // null: no animals
		readonly WorldHabitat habitat_;
		List<life.HitEvent> hits_ = new();
		List<life.Notice> notices_ = new();
		List<Projectile> projectiles_ = new();
		StdHashMap<uint, SortedDictionary<ItemIndex, int>> lodged_ = new(StdHash.of);  // by creature
		uint nextProjectile_ = 1;
		float habitatRefresh_ = 0;
		float packSpoil_ = 0, containerSpoil_ = 0;          // seconds since the pack and containers last spoiled

		// ---- Ground: terrain plus stations ---------------------------------------------------------------------------

		// The ground parts stand on: terrain plus stations (solid, no studs).
		sealed class WorldGround : Ground {
			public WorldGround(SurvivalWorld w) { w_ = w; }
			public override bool intersects(TickBox box) => w_.terrain_.intersects(box) || w_.boxHitsStation(box);
			public override bool studAt(IVec3 pos) => w_.terrain_.studAt(pos);
			public override void studsNear(TickBox box, Action<IVec3> f) { w_.terrain_.studsNear(box, f); }
			public override bool raycast(DVec3 o, DVec3 d, double maxT, ref double t, ref Dir face) {
				bool hit = w_.terrain_.raycast(o, d, maxT, ref t, ref face);
				foreach (Station s in w_.stations_) {
					if (s.vessel != 0) continue;  // afloat: not part of the ground
					TickBox b = w_.stationTicks(s);
					double ts = 0;
					int ax = 0;
					if (SWL.rayBox(o, d, new DVec3((double)b.min.x, (double)b.min.y, (double)b.min.z), new DVec3((double)b.max.x, (double)b.max.y, (double)b.max.z),
					               ref ts, ref ax) &&
					    ts <= maxT && (!hit || ts < t)) {
						hit = true;
						t = ts;
						double[] D = { d.x, d.y, d.z };
						face = ax == 0 ? (D[0] > 0 ? Dir.NegX : Dir.PosX)
						               : ax == 1 ? (D[1] > 0 ? Dir.NegY : Dir.PosY) : (D[2] > 0 ? Dir.NegZ : Dir.PosZ);
					}
				}
				return hit;
			}

			readonly SurvivalWorld w_;
		}

		// ---- Setup ----------------------------------------------------------------------------------------------------

		// A new world: the player stands at the spawn point, at morning.
		public void startNew() {
			time_ = SWL.kStartTimeOfDay * daySeconds();
			terrain_.setIceYear(snowYear());
			long x = 0, z = 0;
			gen_.findSpawn(ref x, ref z);
			long y = terrain_.surfaceY(x, z);
			player_.assign(new Player());
			player_.inv.setRules(rules_);
			player_.pos = new DVec3((x + 0.5) * SWL.kCellM, y * kPlateM, (z + 0.5) * SWL.kCellM);
			player_.spawn = player_.pos;
			if (life_ != null) life_.clear();
			vessels_.Clear();
			nextVessel_ = 1;
			helm_ = aboard_ = 0;
			plots_.Clear();
		}

		public Station station(uint id) {
			foreach (Station s in stations_)
				if (s.id == id) return s;
			return null;
		}

		Station stationMut(uint id) {
			foreach (Station s in stations_)
				if (s.id == id) return s;
			return null;
		}

		bool inReach(DVec3 posM) {
			var eye = new DVec3(player_.pos.x, player_.pos.y + 1.6, player_.pos.z);
			return SWL.dist(eye, posM) <= kReach + 1.0;
		}

		ulong rollSeed(ulong a, ulong b) => noise.mix64(info_.gen.seed ^ noise.mix64(a ^ noise.mix64(b)));

		// ---- Time and climate -----------------------------------------------------------------------------------------

		public float timeOfDay() {
			double d = time_ / daySeconds();
			return (float)(d - G.floor(d));
		}

		public int day() => (int)G.floor(time_ / daySeconds()) + 1;

		public SkyState sky() => skyAt(time_, daySeconds(), info_.seasonDays);  // sun, moon and stars now

		public Calendar calendar() => calendarAt(time_, daySeconds(), info_.seasonDays);  // year, season and day

		public float sunHeight() => (float)sky().sun.y;  // -1..1 (sine of the sun's elevation)

		public float noonSunHeight() => (float)survival.noonSunHeight(calendar().yearFraction);  // the same at today's noon

		// The time, for pb_life.
		public life.Clock clock() {
			var c = new life.Clock();
			c.time = time_;
			c.daySeconds = daySeconds();
			c.timeOfDay = timeOfDay();
			c.sunHeight = sunHeight();
			c.sunNoon = noonSunHeight();
			c.season = (byte)calendar().season;
			return c;
		}

		// A feature's look today (leaves, fruit) from the season and the climate where it stands.
		public void seasonLook(ref world.Feature f) {
			if (features_.def(f.def).crop) return;  // a crop's look is its plot's doing (dead or green), whatever the season
			// The feature carries its own climate: no need to make the ground it stands on.
			var col = new world.Column();
			col.biome = f.biome;
			col.temperature = f.temperature;
			Calendar cal = calendar();
			int season = (int)cal.season;
			f.inSeason = world.tropical(col.biome) ? world.kAllSeasons : (byte)(1 << season);
			world.FeatureDef d = features_.def(f.def);
			f.leaves = world.leafStage(d.foliage, col.biome, world.dailyMeanTemperature(col, cal.dayFraction), season);
		}

		public float airTemperature(DVec3 p) => airTemperatureAt(p, time_);

		public float airTemperatureAt(DVec3 p, double t) {
			world.Column c = terrain_.column((long)G.floor(p.x / SWL.kCellM), (long)G.floor(p.z / SWL.kCellM));
			// Yearly average at the surface, a day-night swing (a little wider in summer and winter, when the sun stands
			// higher or nights are longer), and a little cooler higher up (6.5 C per km).
			double above = G.max(0.0, p.y - G.max(0, c.height) * kPlateM);
			float sunY = (float)skyAt(t, daySeconds(), info_.seasonDays).sun.y;
			float sun = G.clamp(sunY / (float)G.cos(kLatitudeDeg * SWL.kPi / 180), -1.3f, 1.3f);
			// The season: summer warmer and winter colder, by how wide the biome's seasons swing.
			float season = world.seasonalOffset(c.biome, calendarAt(t, daySeconds(), info_.seasonDays).yearFraction);
			return c.temperature + season + 6.0f * sun - 1.0f - (float)(above * 0.0065);
		}

		// The earth a couple of metres down: the column's yearly mean, with a quarter of the seasons' swing, half a season
		// late. What a cellar is kept at.
		public float groundTemperature(DVec3 p) => groundTemperatureAt(p, time_);

		public float groundTemperatureAt(DVec3 p, double t) {
			world.Column c = terrain_.column((long)G.floor(p.x / SWL.kCellM), (long)G.floor(p.z / SWL.kCellM));
			// Earth evens out the day and most of the year: a quarter of the air's seasonal swing, half a season late.
			double yf = calendarAt(t, daySeconds(), info_.seasonDays).yearFraction;
			return c.temperature + 0.25f * world.seasonalOffset(c.biome, yf - 0.125) - 1.0f;
		}

		// From lit stations nearby.
		public float fireWarmth(DVec3 p) {
			float w = 0;
			foreach (Station s in stations_) {
				StationDef d = rules_.station(s.def);
				if (!s.lit || d.warmth <= 0) continue;
				double r = SWL.dist(stationCenter(s), p);
				if (r < d.radius) w = G.max(w, (float)(d.warmth * (1.0 - r / d.radius * 0.5)));
			}
			return w;
		}

		void advance(List<Job> q, Tray @out, float dt, bool working, bool toPack) {
			if (!working) return;
			float left = dt * (1.0f + kCraftingSpeed * skillFraction(Skill.Crafting));  // practised hands
			while (q.Count > 0 && left > 0) {
				Job j = q[0];
				ProcessDef p = rules_.process(j.process);
				float need = p.seconds - j.progress;
				if (left < need) {
					j.progress += left;
					q[0] = j;
					return;
				}
				left -= need;
				foreach (Output o in p.outputs) {
					if (o.part != kNoPart) {
						if (toPack) player_.inv.addPart(o.part, o.material, o.count);
						else {
							var k = new PartKey(o.part, o.material);
							@out.parts.TryGetValue(k, out int n);
							@out.parts[k] = n + o.count;
						}
					} else {
						float f = rules_.item(o.item).perishable() ? j.fresh : 1.0f;
						int over = toPack ? player_.inv.add(o.item, o.count, -1, f) : o.count;
						if (over > 0) @out.add(o.item, over, f);
					}
				}
				j.progress = 0;
				gainSkill(Skill.Crafting, 1.5f);
				if (--j.batches <= 0) q.RemoveAt(0);
				else q[0] = j;
			}
		}

		// Is the station working right now (fuelled, its helper station lit; a sun station by day under open sky)?
		public bool stationWorking(Station s) {
			string why = "";
			return stationWorking(s, ref why);
		}

		public bool stationWorking(Station s, ref string why) {
			StationDef d = rules_.station(s.def);
			if (d.fuel && !s.lit) {
				why = s.fuel > 0 ? "Not lit" : "Needs fuel";
				return false;
			}
			if (d.needsNearby != kHand && !litNearby(d.needsNearby, stationCenter(s), d.radius)) {
				why = "Needs a lit " + rules_.station(d.needsNearby).name + " within " + toStr((int)d.radius) + " m";
				return false;
			}
			if (d.sun) {
				if (sky().sun.y <= 0.05) {
					why = "Waiting for the sun";
					return false;
				}
				if (!underSky(s)) {
					why = "Needs open sky: it's under cover";
					return false;
				}
			}
			return true;
		}

		// How fast it works: 1 for most; a sun station (drying rack, salt pan) is quicker where it's hot and dry and slower
		// where it's cold or damp (kSunSpeedMin .. kSunSpeedMax).
		public float stationSpeed(Station s) {
			StationDef d = rules_.station(s.def);
			if (!d.sun) return 1;
			// Warmth (the air, plus the sun on it) and dry air: 1 at 20 C in middling air, twice that in a desert.
			DVec3 c = stationCenter(s);
			float t = storageTemperatureAt(s, time_, 0, true);
			float m = terrain_.column((long)G.floor(c.x / SWL.kCellM), (long)G.floor(c.z / SWL.kCellM)).moisture;
			float warm = (t + 5.0f) / 30.0f, dry = 1.3f - 0.6f * m;
			return G.clamp(warm * dry, kSunSpeedMin, kSunSpeedMax) * (1.0f + kSurvivalSun * skillFraction(Skill.Survival));
		}

		public void tick(float dt, Activity act) {
			if (dt <= 0) return;
			dt = G.min(dt, 1.0f);
			time_ += dt;
			terrain_.setIceYear(snowYear());  // a new day's ice (closing yesterday's holes)
			aboard_ = act.aboard;
			updateVessels(dt);

			foreach (Station s in stations_) {
				StationDef d = rules_.station(s.def);
				if (d.fuel && s.lit) {
					s.fuel -= dt;
					if (s.fuel <= 0) {
						s.fuel = 0;
						s.lit = false;
					}
				}
			}
			foreach (Station s in stations_)
				if (s.queue.Count > 0) advance(s.queue, s.output, dt * stationSpeed(s), stationWorking(s), false);
			if (!player_.dead) advance(player_.handQueue, player_.handOutput, dt, true, true);

			if (!player_.dead) {
				var e = new Exposure();
				e.airC = airTemperature(player_.pos);
				e.fireC = fireWarmth(player_.pos);
				e.sprinting = act.sprinting;
				Vessel rowing = vessel(helm_);
				e.working = act.working || player_.handQueue.Count > 0 || (rowing != null && rowing.helm.row != 0 && rowing.stats().oars > 0);
				e.swimming = act.swimming;
				e.clothingC = wornWarmth();
				e.load = load();
				e.blocking = player_.blocking;
				e.sick = player_.sick > 0;
				e.tipsy = player_.tipsy;
				updateNeeds(ref player_.needs, info_.difficulty, e, dt);
				fadeFatigue(player_.fatigue, info_.difficulty, dt);
				if (!player_.needs.alive()) player_.dead = true;
			}

			// Wildlife.
			player_.swing = G.max(0.0f, player_.swing - dt);
			if (player_.draw >= 0 && !canDraw().ok) player_.draw = -1;  // put away, out of ammo, or dead
			updateProjectiles(dt);
			habitatRefresh_ += dt;
			if (habitatRefresh_ > 20) {  // harvested things grow back
				habitatRefresh_ = 0;
				habitat_.forget();
			}
			void hurt(float amount, string by) {
				if (player_.dead) return;
				player_.needs.health -= amount;
				if (player_.needs.health <= 0) {
					player_.needs.health = 0;
					player_.dead = true;
					player_.killedBy = by;
				}
			}
			if (life_ != null) {
				var o = new life.Observer();
				o.pos = player_.pos;
				o.present = !player_.dead;
				o.sprinting = act.sprinting;
				o.sneaking = act.sneaking;
				ItemStack held = player_.inv.slots[player_.hotbar];
				if (!held.empty()) {
					o.held = rules_.item(held.item).id;
					o.heldFood = rules_.item(held.item).isFood;
				}
				DifficultyRules dr = difficultyRules(info_.difficulty);
				life_.healthScale = dr.creatureHealth;
				life_.enemySpawnScale = dr.enemySpawns;
				life_.safeCentre = player_.spawn;
				life_.safeRadius = (float)safeRadius;
				if (!freezeLife) life_.update(dt, habitat_, o, clock());
				foreach (life.HitEvent h0 in life_.takeHits()) {
					life.HitEvent h = h0;
					if (h.victim == Life.kPlayer) {
						if (player_.dead) continue;
						float mult = difficultyRules(info_.difficulty).creatureDamage;
						h.damage *= mult;
						h.venom *= mult;
						float before = h.damage;
						guard(ref h);
						// A raised shield takes most of the shove too; armour doesn't.
						if (h.blocked && before > 0) {
							double k = 0.25 + 0.75 * (double)G.clamp(h.damage / before, 0.0f, 1.0f);
							h.knock = new DVec3(h.knock.x * k, h.knock.y * k, h.knock.z * k);
						}
						player_.poison += h.venom;
						string by = "an animal";
						life.Creature c = life_.find(h.attacker);
						if (c != null) by = life_.species().def(c.species).name;
						hurt(h.damage, by);
					}
					hits_.Add(h);
				}
				foreach (life.Notice n in life_.takeNotices()) notices_.Add(n);
				// A seagull made off with the food in your hand.
				foreach (uint id in life_.takeThefts()) {
					ref ItemStack hand = ref player_.inv.slots[player_.hotbar];
					if (hand.empty() || player_.dead) continue;
					string what = SWL.lowerName(rules_.item(hand.item).name);
					if (--hand.count <= 0) hand = new ItemStack();
					string who = "A bird";
					life.Creature c = life_.find(id);
					if (c != null) who = "The " + SWL.lowerName(life_.species().def(c.species).name);
					notices_.Add(new life.Notice(id, who + " snatches the " + what + " out of your hand!", true));
				}
				// Nobody is collecting them (a test, or a server with no one watching): keep the newest.
				if (hits_.Count > 256) hits_.RemoveRange(0, hits_.Count - 128);
				if (notices_.Count > 32) notices_.RemoveRange(0, notices_.Count - 16);
			}
			if (player_.poison > 0 && !player_.dead) {
				float p = G.min(player_.poison, 3.0f * dt);
				player_.poison -= p;
				hurt(p, "venom");
			}
			// Drink wears off.
			if (player_.tipsy > 0 && !player_.dead) {
				float before = player_.tipsy;
				player_.tipsy = G.max(0.0f, player_.tipsy - dt * 100.0f / kTipsyFadeSeconds);
				if (before >= kTipsyLow && player_.tipsy < kTipsyLow) notices_.Add(new life.Notice(0, "Your head clears", false));
			}
			// Food poisoning: now and then you lose some of what you've eaten, until it passes.
			if (player_.sick > 0 && !player_.dead) {
				player_.sick = G.max(0.0f, player_.sick - dt);
				player_.retch -= dt;
				if (player_.sick <= 0) {
					notices_.Add(new life.Notice(0, "You feel better: the food poisoning has passed", true));
				} else if (player_.retch <= 0) {
					player_.retch = kSickRetchSeconds * (float)(0.7 + 0.6 * noise.unit(rollSeed(0x5E7C4, rolls_++)));
					ref Needs n = ref player_.needs;
					n.hunger = G.max(0.0f, n.hunger - 10.0f);
					n.thirst = G.max(0.0f, n.thirst - 6.0f);
					for (int g = 0; g < n.diet.Length; ++g) n.diet[g] = G.max(0.0f, n.diet[g] - 4.0f);
					notices_.Add(new life.Notice(0, "You're sick: you lost some of what you ate", true));
				}
			}
			spoil(dt);
			if (plots_.Count > 0) updatePlots();

			// Forget harvests that have grown back, now and then.
			if (G.fmod(time_, 30.0) < dt) {
				harvested_.eraseWhere((k, v) => {
					var f = new world.Feature();
					return findFeature(k, ref f) && featureAvailable(f);
				});
			}
		}

		public void respawn() {
			if (!difficultyRules(info_.difficulty).keepInventory) {
				player_.inv.clear();
				player_.worn = arrayOf(kWornSlots, () => new ItemStack());
				player_.handQueue.Clear();
				player_.handOutput = new Tray();
			}
			player_.needs = new Needs();
			player_.needs.hunger = 70;
			player_.needs.thirst = 70;
			player_.pos = player_.spawn;
			// The spawn point may have been dug out or built over: stand on whatever is there now.
			long x = (long)G.floor(player_.pos.x / SWL.kCellM), z = (long)G.floor(player_.pos.z / SWL.kCellM);
			player_.pos.y = G.max(player_.pos.y, terrain_.surfaceY(x, z) * kPlateM);
			player_.dead = false;
			player_.poison = 0;
			player_.sick = 0;
			player_.retch = 0;
			player_.tipsy = 0;
			player_.swing = 0;
			player_.blocking = false;
			player_.killedBy = "";
		}

		// ---- Features -------------------------------------------------------------------------------------------------

		public bool featureAvailable(world.Feature f) {
			if (!harvested_.TryGetValue(f.id, out double at)) return true;
			world.FeatureDef d = features_.def(f.def);
			if (d.regrowDays <= 0) return false;
			return time_ >= at + d.regrowDays * daySeconds();
		}

		// Features of a chunk that are standing (not harvested, or grown back).
		public void standingFeatures(long cx, long cz, List<world.Feature> @out) {
			int start = @out.Count;
			gen_.features(cx, cz, @out);
			// Drop harvested ones, and ones whose ground has been dug away. Only an edit can take the ground from under a
			// feature on land (it stands on its column's top cell), so this never needs the chunk's columns: the game asks
			// for chunks far out that the terrain hasn't made, and making them here would stall the frame.
			int w = start;
			for (int i = start; i < @out.Count; ++i) {
				world.Feature f = @out[i];
				if (!featureAvailable(f)) continue;
				world.Mat m = world.Mat.Air;
				if (f.y > 0) {
					world.CellPos c = SWL.cellAt(new DVec3(f.x, f.y - 0.01, f.z));
					if (terrain_.editAt(c.x, c.y, c.z, ref m) && (m == world.Mat.Air || world.tilled(m))) continue;  // dug, or hoed
				}
				seasonLook(ref f);
				@out[w++] = f;
			}
			@out.RemoveRange(w, @out.Count - w);
			// The crops standing on this chunk's plots.
			foreach (var kv in plots_.items()) {
				Plot p = kv.Value;
				if (p.bare()) continue;
				if (floorDiv(p.cell.x, world.kChunkCells) != cx || floorDiv(p.cell.z, world.kChunkCells) != cz) continue;
				var f = new world.Feature();
				cropFeature(p, ref f);
				@out.Add(f);
			}
		}

		public bool findFeature(ulong id, ref world.Feature @out) {
			if (isCropFeature(id)) {
				Plot p = plotOfFeature(id);
				if (p == null) return false;
				cropFeature(p, ref @out);
				return true;
			}
			// The game asks about the same tree every frame while you aim at it; features never move, so remember the last
			// few.
			for (int i = 0; i < foundCount_; ++i)
				if (foundFeatures_[i].id == id) {
					@out = foundFeatures_[i];
					seasonLook(ref @out);
					return true;
				}
			long gx = (int)(uint)(id >> 32), gz = (int)(uint)id;
			const long G6 = 6;
			var fs = new List<world.Feature>();
			for (long cx = floorDiv(gx * G6, world.kChunkCells); cx <= floorDiv(gx * G6 + G6 - 1, world.kChunkCells); ++cx)
				for (long cz = floorDiv(gz * G6, world.kChunkCells); cz <= floorDiv(gz * G6 + G6 - 1, world.kChunkCells); ++cz) {
					fs.Clear();
					gen_.features(cx, cz, fs);
					foreach (world.Feature f in fs)
						if (f.id == id) {
							@out = f;
							seasonLook(ref @out);
							foundFeatures_[foundNext_] = f;
							foundNext_ = (foundNext_ + 1) % foundFeatures_.Length;
							foundCount_ = G.max(foundCount_, foundNext_ == 0 ? foundFeatures_.Length : foundNext_);
							return true;
						}
				}
			return false;
		}

		// Can the player harvest it now, and how long does it take?
		public Result canHarvest(ulong id) {
			float s = 0;
			return canHarvest(id, ref s);
		}

		public Result canHarvest(ulong id, ref float seconds) {
			if (player_.dead) return Result.no("");
			if (isCropFeature(id)) return canReap(id, ref seconds);
			var f = new world.Feature();
			if (!findFeature(id, ref f) || !featureAvailable(f)) return Result.no("Nothing there");
			world.FeatureDef d = features_.def(f.def);
			if (!inReach(new DVec3(f.x, f.y + G.min(1.0, (double)d.height * 0.5), f.z))) return Result.no("Too far away");
			float s = d.seconds;
			if (d.tool != "hand") {
				int slot = player_.inv.bestTool(d.tool);
				if (slot < 0) return Result.no("Needs " + (d.tool == "axe" ? "an " : "a ") + d.tool);
				ToolInfo t = rules_.item(player_.inv.slots[slot].item).tool;
				if (t.tier < d.tier) return Result.no("Needs a better " + d.tool);
				s /= t.speed;
			} else {
				int knife = player_.inv.bestTool("knife");
				if (knife >= 0) s /= rules_.item(player_.inv.slots[knife].item).tool.speed * 1.25f;  // a blade helps cut plants
			}
			if (player_.needs.stamina < 5) s *= 1.5f;  // tired
			s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);  // short of protein, or drink
			seconds = s;
			return Result.yes(d.name + " (" + SWL.fmtSeconds(s) + ")");
		}

		public Result harvest(ulong id) {
			if (isCropFeature(id)) return reap(id);
			Result r = canHarvest(id);
			if (!r.ok) return r;
			var f = new world.Feature();
			findFeature(id, ref f);
			world.FeatureDef d = features_.def(f.def);
			if (d.tool != "hand") {
				int slot = player_.inv.bestTool(d.tool);
				if (player_.inv.wear(slot, wearAmount())) r.message = "Your " + d.tool + " broke! ";
				else r.message = "";
			} else {
				r.message = "";
			}
			player_.needs.stamina = G.max(0.0f, player_.needs.stamina - 4.0f);
			// Drops: each between min and max, rolled from the world seed, the feature and how many harvests came before.
			string got = "";
			for (int i = 0; i < d.drops.Count; ++i) {
				world.FeatureDrop dr = d.drops[i];
				ItemIndex item = rules_.findItem(dr.item);
				if (item == kNoItem) continue;
				if ((dr.seasons & f.inSeason) == 0) continue;  // out of season (berries in winter)
				if (f.leaves == world.LeafStage.Bare && d.foliage == world.Foliage.Deciduous && dr.item == "pb:leaves") continue;
				ulong h = rollSeed(id ^ ((ulong)i << 56), rolls_);
				int n = dr.min + (int)(noise.unit(h) * (double)(dr.max - dr.min + 1));
				n = G.clamp(n, dr.min, dr.max);
				if (n <= 0) continue;
				// A practised forager finds more: up to kSurvivalDrops as much, the odd one rolled.
				float more = (float)n * kSurvivalDrops * skillFraction(Skill.Survival);
				n += (int)more + (noise.unit(noise.mix64(h)) < (double)(more - G.floor(more)) ? 1 : 0);
				int over = player_.inv.add(item, n);
				if (over > 0) {
					player_.handOutput.items.TryGetValue(item, out int had);
					player_.handOutput.items[item] = had + over;
				}
				if (got.Length > 0) got += ", ";
				got += toStr(n) + " " + rules_.item(item).name;
			}
			++rolls_;
			harvested_[id] = time_;
			habitat_.forgetChunk(world.chunkKey(floorDiv((long)G.floor(f.x / SWL.kCellM), world.kChunkCells),
			                                    floorDiv((long)G.floor(f.z / SWL.kCellM), world.kChunkCells)));
			if (life_ != null && startsWith(d.id, "nest")) life_.disturb(new DVec3(f.x, f.y, f.z), 16);  // the geese and swans about it come for you
			r.message += got.Length == 0 ? "Nothing useful" : "+ " + got;
			string up = gainSkill(Skill.Survival, got.Length == 0 ? 0.5f : 2.0f);
			if (up.Length > 0) r.message += ". " + up;
			return r;
		}

		// ---- Terrain --------------------------------------------------------------------------------------------------

		public bool waterAt(DVec3 p) {
			world.CellPos c = SWL.cellAt(p);
			return terrain_.water(c.x, c.y, c.z);
		}

		bool cellBlocked(world.CellPos c, bool checkPlayer) {
			string why = "";
			return cellBlocked(c, checkPlayer, ref why);
		}

		bool cellBlocked(world.CellPos c, bool checkPlayer, ref string why) {
			var b = new Blockers();
			gatherBlockers(c, c, b);
			if (blockedBy(b, c, ref why)) return true;
			if (checkPlayer) {
				var lo = new DVec3(player_.pos.x - kPlayerWidth / 2, player_.pos.y, player_.pos.z - kPlayerWidth / 2);
				var hi = new DVec3(player_.pos.x + kPlayerWidth / 2, player_.pos.y + kPlayerHeight, player_.pos.z + kPlayerWidth / 2);
				DVec3 clo = new DVec3(c.x * SWL.kCellM, c.y * kPlateM, c.z * SWL.kCellM), chi = new DVec3((c.x + 1) * SWL.kCellM, (c.y + 1) * kPlateM, (c.z + 1) * SWL.kCellM);
				if (lo.x < chi.x && clo.x < hi.x && lo.y < chi.y && clo.y < hi.y && lo.z < chi.z && clo.z < hi.z) {
					why = "You're standing there";
					return true;
				}
			}
			return false;
		}

		void gatherBlockers(world.CellPos lo, world.CellPos hi, Blockers @out) {
			// The cells and the layer on top of them: something resting on a cell's studs counts too.
			TickBox a = SWL.cellTicks(lo), b = SWL.cellTicks(hi);
			var box = new TickBox(a.min, new IVec3(b.max.x, b.max.y + 1, b.max.z));
			foreach (PartInstance p in scene_.parts()) {
				TickBox pb = scene_.worldBounds(p);
				if (SWL.overlaps(pb, box)) @out.parts.Add(pb);
			}
			for (long cx = floorDiv(lo.x, world.kChunkCells); cx <= floorDiv(hi.x, world.kChunkCells); ++cx)
				for (long cz = floorDiv(lo.z, world.kChunkCells); cz <= floorDiv(hi.z, world.kChunkCells); ++cz)
					standingFeatures(cx, cz, @out.features);
		}

		// A part, a station or a feature.
		bool blockedBy(Blockers b, world.CellPos c) {
			string why = "";
			return blockedBy(b, c, ref why);
		}

		bool blockedBy(Blockers b, world.CellPos c, ref string why) {
			TickBox box = SWL.cellTicks(c);
			var above = new TickBox(new IVec3(box.min.x, box.max.y, box.min.z), new IVec3(box.max.x, box.max.y + 1, box.max.z));
			foreach (TickBox pb in b.parts)
				if (SWL.overlaps(pb, box) || SWL.overlaps(pb, above)) {
					why = "A part is built there";
					return true;
				}
			if (boxHitsStation(box) || boxHitsStation(above)) {
				why = "A workstation stands there";
				return true;
			}
			// Standing features on this cell (or rooted on it).
			foreach (world.Feature f in b.features) {
				world.CellPos fc = SWL.cellAt(new DVec3(f.x, f.y - 0.01, f.z));
				if (fc.x == c.x && fc.z == c.z && (fc.y == c.y || (fc.y + 1 == c.y && features_.def(f.def).radius > 0))) {
					why = features_.def(f.def).name + " is in the way";
					return true;
				}
			}
			return false;
		}

		// One cell with the best tool, before tiredness.
		float digSeconds(world.Mat m) {
			string why = "";
			return digSeconds(m, ref why);
		}

		float digSeconds(world.Mat m, ref string why) {
			world.MatInfo mi = world.matInfo(m);
			int slot = digToolSlot(m);
			if (mi.tool == "pick") {
				if (slot < 0) {
					why = mi.name + (m == world.Mat.Ice ? " needs a pick or an axe" : " needs a pick");
					return -1;
				}
				ToolInfo t = rules_.item(player_.inv.slots[slot].item).tool;
				if (t.tier < (mi.hardness > 3.2f ? 1 : 0)) {
					why = mi.name + " needs a copper pick or better";
					return -1;
				}
				return mi.hardness * 0.8f / t.speed;
			}
			if (slot >= 0) return mi.hardness * 0.4f / rules_.item(player_.inv.slots[slot].item).tool.speed;
			return mi.hardness;
		}

		public List<world.CellPos> digCells(world.CellPos c, Dir face, bool one = false) {
			var @out = new List<world.CellPos>();
			world.Mat aimed = terrain_.cell(c.x, c.y, c.z);
			if (aimed == world.Mat.Air) return @out;
			@out.Add(c);
			int slot = digToolSlot(aimed);
			if (one || slot < 0) return @out;
			// The patch lies across the face: two axes in its plane, and the normal pointing out of it.
			IVec3 n = dirVector(face);
			IVec3 u = n.x != 0 ? new IVec3(0, 1, 0) : new IVec3(1, 0, 0);
			IVec3 v = n.z != 0 ? new IVec3(0, 1, 0) : new IVec3(0, 0, 1);
			const int h = kDigSpan / 2;
			var more = new List<world.CellPos>();
			world.CellPos lo = c, hi = c;
			for (int a = -h; a <= h; ++a)
				for (int b = -h; b <= h; ++b) {
					if (a == 0 && b == 0) continue;
					var p = new world.CellPos(c.x + a * u.x + b * v.x, c.y + a * u.y + b * v.y, c.z + a * u.z + b * v.z);
					if (p.y < SWL.kDeepestDig) continue;
					world.Mat m = terrain_.cell(p.x, p.y, p.z);
					// Solid, open on the side you dig from, and the same tool's work (a shovel leaves the rock in a bank of
					// earth).
					if (m == world.Mat.Air || terrain_.cell(p.x + n.x, p.y + n.y, p.z + n.z) != world.Mat.Air) continue;
					if (digToolSlot(m) != slot || digSeconds(m) < 0) continue;
					more.Add(p);
					lo = new world.CellPos(G.min(lo.x, p.x), G.min(lo.y, p.y), G.min(lo.z, p.z));
					hi = new world.CellPos(G.max(hi.x, p.x), G.max(hi.y, p.y), G.max(hi.z, p.z));
				}
			if (more.Count == 0) return @out;
			// Nothing built, placed or growing on it.
			var blockers = new Blockers();
			gatherBlockers(lo, hi, blockers);
			foreach (world.CellPos p in more)
				if (!blockedBy(blockers, p)) @out.Add(p);
			return @out;
		}

		public Result canDig(world.CellPos c, Dir face, bool one) {
			float s = 0;
			return canDig(c, face, one, ref s, null);
		}

		public Result canDig(world.CellPos c, Dir face, bool one, ref float seconds, List<world.CellPos> cells = null) {
			if (cells != null) cells.Clear();
			if (player_.dead) return Result.no("");
			world.Mat m = terrain_.cell(c.x, c.y, c.z);
			if (m == world.Mat.Air) return Result.no("Nothing to dig");
			if (!inReach(SWL.cellCenterM(c))) return Result.no("Too far away");
			if (c.y < SWL.kDeepestDig) return Result.no("Too deep");
			string why = "";
			// Only what's on top blocks digging; the player standing on it is fine.
			if (cellBlocked(c, false, ref why)) return Result.no(why);
			float s = digSeconds(m, ref why);
			if (s < 0) return Result.no(why);
			List<world.CellPos> area = digCells(c, face, one);
			if (area.Count > 1) {
				// Each cell's time, but a patch goes quicker than the cells one at a time: the square root of the count.
				float sum = 0;
				foreach (world.CellPos p in area) sum += digSeconds(terrain_.cell(p.x, p.y, p.z));
				s = sum / G.sqrt((float)area.Count);
			}
			s /= 1.0f + kMiningSpeed * skillFraction(Skill.Mining);  // a practised digger
			if (player_.needs.stamina < 5) s *= 1.5f;
			s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);
			seconds = s;
			string msg = world.matInfo(m).name;
			if (area.Count > 1) msg += ": " + toStr(area.Count) + " studs";
			if (cells != null) cells.AddRange(area);
			return Result.yes(msg + " (" + SWL.fmtSeconds(s) + ")");
		}

		public Result dig(world.CellPos c, Dir face, bool one = false) {
			var area = new List<world.CellPos>();
			float unused = 0;
			Result r = canDig(c, face, one, ref unused, area);
			if (!r.ok) return r;
			r.message = "";
			float scale = G.sqrt((float)area.Count);
			int toolSlot = digToolSlot(terrain_.cell(c.x, c.y, c.z));
			string toolKind = toolSlot >= 0 ? rules_.item(player_.inv.slots[toolSlot].item).tool.kind : "";
			if (toolSlot >= 0 && player_.inv.wear(toolSlot, wearAmount() * scale)) r.message = "Your " + toolKind + " broke! ";
			// Snow lying on the top of the ground comes away with it. Look before anything is dug, so a column dug from the
			// top down gives its snow once.
			var snowTop = new bool[area.Count];
			bool holeInIce = false;
			for (int i = 0; i < area.Count; ++i) {
				world.CellPos p = area[i];
				world.Mat m = terrain_.cell(p.x, p.y, p.z);
				snowTop[i] = m != world.Mat.Snow && m != world.Mat.Ice && p.y + 1 > 0 && terrain_.surfaceY(p.x, p.z) == p.y + 1 &&
				             world.snowy(p.x, p.z, terrain_.column(p.x, p.z), snowYear());
				holeInIce = holeInIce || (p.y == world.kIceY && m == world.Mat.Ice && terrain_.frozenOver(p.x, p.z));
			}
			var got = new List<(ItemIndex item, int n)>();  // in the order they first came
			void gain(ItemIndex it) {
				if (it == kNoItem) return;
				for (int j = 0; j < got.Count; ++j)
					if (got[j].item == it) {
						got[j] = (it, got[j].n + 1);
						return;
					}
				got.Add((it, 1));
			}
			ItemIndex snow = rules_.findItem("pb:snow");
			var chunks = new List<ulong>();
			for (int i = 0; i < area.Count; ++i) {
				world.CellPos p = area[i];
				world.Mat m = terrain_.cell(p.x, p.y, p.z);
				if (world.tilled(m)) {  // a plot dug out is a plot no more
					ulong pk = plotKey(p.x, p.z);
					if (plots_.TryGetValue(pk, out Plot pl) && pl.cell.y == p.y) dropPlot(pk);
				}
				terrain_.setCell(p.x, p.y, p.z, world.Mat.Air);
				gain(rules_.digItem(m));
				if (snowTop[i]) gain(snow);
				ulong k = world.chunkKey(floorDiv(p.x, world.kChunkCells), floorDiv(p.z, world.kChunkCells));
				if (!chunks.Contains(k)) chunks.Add(k);
			}
			foreach (ulong k in chunks) habitat_.forgetChunk(k);
			player_.needs.stamina = G.max(0.0f, player_.needs.stamina - 3.0f * scale);
			for (int i = 0; i < got.Count; ++i) {
				var (it, n) = got[i];
				int over = player_.inv.add(it, n);
				if (over > 0) {
					player_.handOutput.items.TryGetValue(it, out int had);
					player_.handOutput.items[it] = had + over;
				}
				r.message += (i == 0 ? "+ " : ", ") + toStr(n) + " " + rules_.item(it).name;
			}
			if (holeInIce) r.message += ". A hole in the ice: water to drink and fill pots (it freezes over again tomorrow)";
			string up = gainSkill(Skill.Mining, 0.5f * (float)area.Count);
			if (up.Length > 0) r.message += ". " + up;
			return r;
		}

		// The pack slot of the tool that digs it best (-1: none).
		int digToolSlot(world.Mat m) {
			world.MatInfo mi = world.matInfo(m);
			if (mi.tool != "pick") return player_.inv.bestTool("shovel");
			int pick = player_.inv.bestTool("pick");
			if (pick >= 0 || m != world.Mat.Ice) return pick;
			return player_.inv.bestTool("axe");  // ice can be chopped
		}

		public Result canPlaceTerrain(world.CellPos c, int slot) {
			if (player_.dead) return Result.no("");
			if (slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ItemStack s = player_.inv.slots[slot];
			if (s.empty() || !rules_.item(s.item).placesTerrain) return Result.no("That can't be placed as ground");
			if (terrain_.solid(c.x, c.y, c.z)) return Result.no("Something is already there");
			if (!inReach(SWL.cellCenterM(c))) return Result.no("Too far away");
			// It has to lean on something: ground on one of its six sides, or the sea floor below water.
			bool supported = terrain_.solid(c.x - 1, c.y, c.z) || terrain_.solid(c.x + 1, c.y, c.z) ||
			                 terrain_.solid(c.x, c.y - 1, c.z) || terrain_.solid(c.x, c.y + 1, c.z) ||
			                 terrain_.solid(c.x, c.y, c.z - 1) || terrain_.solid(c.x, c.y, c.z + 1);
			if (!supported) return Result.no("It needs ground next to it");
			string why = "";
			if (cellBlocked(c, true, ref why)) return Result.no(why);
			return Result.yes();
		}

		public Result placeTerrain(world.CellPos c, int slot) {
			Result r = canPlaceTerrain(c, slot);
			if (!r.ok) return r;
			ref ItemStack s = ref player_.inv.slots[slot];
			Plot p = plotAt(c);
			if (p != null && c.y == p.cell.y + 1) dropPlot(plotKey(c.x, c.z));  // buried
			terrain_.setCell(c.x, c.y, c.z, rules_.item(s.item).terrain);
			if (--s.count <= 0) s = new ItemStack();
			return r;
		}

		// ---- Stations -------------------------------------------------------------------------------------------------

		// The cells a station would cover.
		public void stationBox(StationIndex def, world.CellPos cell, int rot, ref world.CellPos lo, ref world.CellPos hi) {
			StationDef d = rules_.station(def);
			bool turned = (rot & 1) != 0;
			int fx = turned ? d.footprint[1] : d.footprint[0], fz = turned ? d.footprint[0] : d.footprint[1];
			lo = cell;
			hi = new world.CellPos(cell.x + fx, cell.y + d.footprint[2], cell.z + fz);  // exclusive
		}

		TickBox stationTicks(Station s) {
			world.CellPos lo = default, hi = default;
			stationBox(s.def, s.cell, s.rot, ref lo, ref hi);
			return new TickBox(new IVec3(lo.x * kTicksPerStud, lo.y * kTicksPerPlate, lo.z * kTicksPerStud),
			                   new IVec3(hi.x * kTicksPerStud, hi.y * kTicksPerPlate, hi.z * kTicksPerStud));
		}

		public DVec3 stationCenter(Station s) {
			TickBox b = stationTicks(s);
			var c = new DVec3((b.min.x + b.max.x) * 0.5, (b.min.y + b.max.y) * 0.5, (b.min.z + b.max.z) * 0.5);
			if (s.vessel != 0) {
				Vessel v = vessel(s.vessel);
				if (v != null) return v.ticksToWorld(c);
			}
			return new DVec3(c.x * kTickM, c.y * kTickM, c.z * kTickM);
		}

		bool boxHitsStation(TickBox t, uint except = 0) {
			foreach (Station s in stations_)
				if (s.vessel == 0 && s.id != except && SWL.overlaps(stationTicks(s), t)) return true;
			return false;
		}

		// Is a lit station of kind `def` within `radius` metres of `posM`?
		public bool litNearby(StationIndex def, DVec3 p, float radius) {
			foreach (Station s in stations_)
				if (s.def == def && s.lit && SWL.dist(stationCenter(s), p) <= radius) return true;
			return false;
		}

		public Result canPlaceStation(int slot, world.CellPos cell, int rot) {
			if (player_.dead) return Result.no("");
			if (slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ItemStack s = player_.inv.slots[slot];
			if (s.empty() || rules_.item(s.item).placesStation == kHand) return Result.no("That isn't a workstation");
			StationIndex def = rules_.item(s.item).placesStation;
			world.CellPos lo = default, hi = default;
			stationBox(def, cell, rot, ref lo, ref hi);
			if (!inReach(new DVec3((lo.x + hi.x) * 0.5 * SWL.kCellM, lo.y * kPlateM, (lo.z + hi.z) * 0.5 * SWL.kCellM))) return Result.no("Too far away");
			// The space must be clear; the ground under at least most of it must be solid.
			int under = 0, total = 0;
			for (long x = lo.x; x < hi.x; ++x)
				for (long z = lo.z; z < hi.z; ++z) {
					++total;
					if (terrain_.solid(x, lo.y - 1, z)) ++under;
					for (long y = lo.y; y < hi.y; ++y)
						if (terrain_.solid(x, y, z)) return Result.no("The ground is in the way");
					if (terrain_.water(x, lo.y, z)) return Result.no("Not in water");
				}
			if (under * 3 < total * 2) return Result.no("It needs flat ground under it");
			var t = new TickBox(new IVec3(lo.x * kTicksPerStud, lo.y * kTicksPerPlate, lo.z * kTicksPerStud),
			                    new IVec3(hi.x * kTicksPerStud, hi.y * kTicksPerPlate, hi.z * kTicksPerStud));
			if (boxHitsStation(t)) return Result.no("Another workstation is in the way");
			foreach (PartInstance p in scene_.parts())
				if (SWL.overlaps(scene_.worldBounds(p), t)) return Result.no("A part is in the way");
			// Trees and rocks in the footprint.
			var fs = new List<world.Feature>();
			for (long cx = floorDiv(lo.x, world.kChunkCells); cx <= floorDiv(hi.x - 1, world.kChunkCells); ++cx)
				for (long cz = floorDiv(lo.z, world.kChunkCells); cz <= floorDiv(hi.z - 1, world.kChunkCells); ++cz)
					standingFeatures(cx, cz, fs);
			foreach (world.Feature f in fs) {
				world.FeatureDef d = features_.def(f.def);
				double r = d.radius * f.scale;
				if (f.x + r > lo.x * SWL.kCellM && f.x - r < hi.x * SWL.kCellM && f.z + r > lo.z * SWL.kCellM && f.z - r < hi.z * SWL.kCellM &&
				    f.y < hi.y * kPlateM && f.y + d.height * f.scale > lo.y * kPlateM)
					return Result.no(d.name + " is in the way");
			}
			// Not inside the player.
			var plo = new DVec3(player_.pos.x - kPlayerWidth / 2, player_.pos.y, player_.pos.z - kPlayerWidth / 2);
			var phi = new DVec3(player_.pos.x + kPlayerWidth / 2, player_.pos.y + kPlayerHeight, player_.pos.z + kPlayerWidth / 2);
			if (plo.x < hi.x * SWL.kCellM && lo.x * SWL.kCellM < phi.x && plo.y < hi.y * kPlateM && lo.y * kPlateM < phi.y &&
			    plo.z < hi.z * SWL.kCellM && lo.z * SWL.kCellM < phi.z)
				return Result.no("You're standing there");
			return Result.yes(rules_.station(def).name);
		}

		public Result placeStation(int slot, world.CellPos cell, int rot) {
			Result r = canPlaceStation(slot, cell, rot);
			if (!r.ok) return r;
			ref ItemStack s = ref player_.inv.slots[slot];
			var st = new Station();
			st.id = nextStation_++;
			st.def = rules_.item(s.item).placesStation;
			st.cell = cell;
			st.rot = rot & 3;
			st.items = arrayOf(rules_.station(st.def).slots, () => new ItemStack());
			st.updated = time_;
			stations_.Add(st);
			if (--s.count <= 0) s = new ItemStack();
			return Result.yes("Placed " + rules_.station(st.def).name);
		}

		public Result pickUpStation(uint id) {
			Station s = stationMut(id);
			if (s == null) return Result.no("Nothing there");
			if (!inReach(stationCenter(s))) return Result.no("Too far away");
			if (s.queue.Count > 0) return Result.no("It's still working; cancel its jobs first");
			if (!s.output.empty()) return Result.no("Take what it made first");
			foreach (ItemStack it in s.items)
				if (!it.empty()) return Result.no("Empty it first");
			// Parts resting on it would float.
			TickBox t = stationTicks(s);
			var above = new TickBox(new IVec3(t.min.x, t.max.y, t.min.z), new IVec3(t.max.x, t.max.y + 1, t.max.z));
			Vessel v = s.vessel != 0 ? vessel(s.vessel) : null;
			if (v != null) {
				if (v.scene().solidIn(above)) return Result.no("Something is built on it");
			} else {
				foreach (PartInstance p in scene_.parts())
					if (SWL.overlaps(scene_.worldBounds(p), above)) return Result.no("Something is built on it");
			}
			StationDef d = rules_.station(s.def);
			if (player_.inv.room(d.item) < 1) return Result.no("Your pack is full");
			player_.inv.add(d.item, 1);
			// Unburnt fuel is lost: a fire can't be packed up.
			stations_.RemoveAt(stations_.FindIndex(x => ReferenceEquals(x, s)));
			if (v != null) refreshVessel(v);
			return Result.yes("Picked up " + d.name);
		}

		public Result addFuel(uint id, int slot, int count) {
			Station s = stationMut(id);
			if (s == null) return Result.no("Nothing there");
			if (!rules_.station(s.def).fuel) return Result.no("It doesn't burn fuel");
			if (slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ref ItemStack st = ref player_.inv.slots[slot];
			if (st.empty() || rules_.item(st.item).fuelSeconds <= 0) return Result.no("That doesn't burn");
			count = G.min(count, st.count);
			const float kMaxFuel = 3600;
			float each = rules_.item(st.item).fuelSeconds;
			count = G.min(count, (int)((kMaxFuel - s.fuel) / each));
			if (count <= 0) return Result.no("It's full of fuel");
			s.fuel += each * (float)count;
			st.count -= count;
			if (st.count <= 0) st = new ItemStack();
			return Result.yes("Added " + toStr(count) + " fuel");
		}

		public Result setLit(uint id, bool lit) {
			Station s = stationMut(id);
			if (s == null) return Result.no("Nothing there");
			if (!rules_.station(s.def).fuel) return Result.no("It doesn't burn");
			if (lit && s.fuel <= 0) return Result.no("Add fuel first");
			if (lit && waterAt(stationCenter(s))) return Result.no("It's under water");
			s.lit = lit;
			return Result.yes(lit ? "Lit" : "Put out");
		}

		// 0 = the hand tray.
		public Result takeOutput(uint id) {
			Tray t = null;
			if (id == 0) t = player_.handOutput;
			else if (stationMut(id) is Station s) t = s.output;
			if (t == null) return Result.no("Nothing there");
			if (t.empty()) return Result.no("Nothing to take");
			bool left = false;
			if (id != 0) catchUp(id);
			foreach (ItemIndex item in t.items.Keys.ToList()) {
				int over = player_.inv.add(item, t.items[item], -1, t.freshOf(item));
				if (over > 0) {
					t.items[item] = over;
					left = true;
				} else {
					t.fresh.Remove(item);
					t.items.Remove(item);
				}
			}
			foreach (var kv in t.parts) player_.inv.addPart(kv.Key.first, kv.Key.second, kv.Value);
			t.parts.Clear();
			return left ? Result.yes("Your pack is full; some is left") : Result.yes("Taken");
		}

		// A station hit along a ray (metres), nearest first.
		public bool raycastStation(DVec3 o, DVec3 d, double maxM, ref uint id, ref double t) {
			bool hit = false;
			foreach (Station s in stations_) {
				TickBox b = stationTicks(s);
				double ts = 0;
				if (s.vessel != 0) {
					// Aboard: the ray in the vessel's frame (turning keeps lengths, so the distance along it is the same).
					Vessel v = vessel(s.vessel);
					if (v == null) continue;
					DVec3 lo = v.toLocal(o), ld = v.dirToLocal(d);
					if (SWL.rayBox(lo, ld, new DVec3(b.min.x * kTickM, b.min.y * kTickM, b.min.z * kTickM), new DVec3(b.max.x * kTickM, b.max.y * kTickM, b.max.z * kTickM), ref ts) &&
					    ts <= maxM && (!hit || ts < t)) {
						hit = true;
						t = ts;
						id = s.id;
					}
					continue;
				}
				if (SWL.rayBox(o, d, new DVec3(b.min.x * kTickM, b.min.y * kTickM, b.min.z * kTickM), new DVec3(b.max.x * kTickM, b.max.y * kTickM, b.max.z * kTickM), ref ts) &&
				    ts <= maxM && (!hit || ts < t)) {
					hit = true;
					t = ts;
					id = s.id;
				}
			}
			return hit;
		}

		// ---- Crafting -------------------------------------------------------------------------------------------------

		public List<Job> jobs(uint owner) {
			if (owner == 0) return player_.handQueue;
			Station s = station(owner);
			return s != null ? s.queue : null;
		}

		// Why a process can or can't be queued at `owner` (0 = by hand) right now; `maxBatches` is how many you could
		// afford.
		public Result canQueue(uint owner, ProcessIndex pi, int batches) {
			int m = 0;
			return canQueue(owner, pi, batches, ref m);
		}

		public Result canQueue(uint owner, ProcessIndex pi, int batches, ref int maxBatches) {
			maxBatches = 0;
			if (player_.dead) return Result.no("");
			if (pi >= rules_.processes().Count) return Result.no("Unknown process");
			ProcessDef p = rules_.process(pi);
			if (owner == 0) {
				if (p.station != kHand) return Result.no("Needs a " + rules_.station(p.station).name);
			} else {
				Station s = station(owner);
				if (s == null) return Result.no("Nothing there");
				if (s.def != p.station) return Result.no("Not made here");
				if (!inReach(stationCenter(s))) return Result.no("Too far away");
			}
			List<Job> q = jobs(owner);
			if (q != null && q.Count >= kMaxQueue) return Result.no("The queue is full");
			// Tools: carried, and enough uses left for every batch.
			foreach (string kind in p.tools)
				if (player_.inv.bestTool(kind) < 0) return Result.no("Needs " + (kind == "axe" ? "an " : "a ") + kind);
			int afford = 999;
			foreach (Amount a in p.inputs) afford = G.min(afford, player_.inv.count(a.item) / G.max(1, a.count));
			maxBatches = afford;
			if (afford < batches || afford == 0) {
				foreach (Amount a in p.inputs)
					if (player_.inv.count(a.item) < a.count * G.max(1, batches))
						return Result.no("Needs " + toStr(a.count * G.max(1, batches)) + " " + rules_.item(a.item).name);
			}
			if (batches < 1) return Result.no("");
			return Result.yes();
		}

		public Result queue(uint owner, ProcessIndex pi, int batches) {
			Result r = canQueue(owner, pi, batches);
			if (!r.ok) return r;
			ProcessDef p = rules_.process(pi);
			// What comes out is as fresh as the food that went in (cooking spoiled meat gives spoiled cooked meat).
			float freshSum = 0;
			int freshCount = 0;
			foreach (Amount a in p.inputs) {
				float f = 1;
				player_.inv.remove(a.item, a.count * batches, ref f);
				if (rules_.item(a.item).perishable()) {
					freshSum += f * (float)(a.count * batches);
					freshCount += a.count * batches;
				}
			}
			string broke = "";
			foreach (string kind in p.tools) {
				int slot = player_.inv.bestTool(kind);
				if (slot >= 0 && player_.inv.wear(slot, wearAmount() * (float)batches)) broke = "Your " + kind + " broke! ";
			}
			var j = new Job();
			j.process = pi;
			j.batches = batches;
			if (freshCount > 0) j.fresh = freshSum / (float)freshCount;
			if (owner == 0) player_.handQueue.Add(j);
			else stationMut(owner).queue.Add(j);
			return Result.yes(broke + "Queued " + p.name + (batches > 1 ? " x" + toStr(batches) : ""));
		}

		public Result cancel(uint owner, int index) {
			List<Job> q = null;
			if (owner == 0) q = player_.handQueue;
			else if (stationMut(owner) is Station s) q = s.queue;
			if (q == null || index < 0 || index >= q.Count) return Result.no("No such job");
			Job j = q[index];
			q.RemoveAt(index);
			// Materials of the unfinished batches come back (tool wear doesn't).
			ProcessDef p = rules_.process(j.process);
			foreach (Amount a in p.inputs) {
				float f = rules_.item(a.item).perishable() ? j.fresh : 1.0f;
				int over = player_.inv.add(a.item, a.count * j.batches, -1, f);
				if (over > 0) player_.handOutput.add(a.item, over, f);
			}
			return Result.yes("Cancelled");
		}

		// ---- Eating and drinking --------------------------------------------------------------------------------------

		// How much the food in a slot would fill you now (1 = fully, down to 0.25 when you're tired of it).
		public float variety(ItemIndex item) {
			if (item == kNoItem) return 1;
			return varietyFactor(player_.fatigue.TryGetValue(rules_.item(item).id, out float f) ? f : 0.0f, info_.difficulty);
		}

		public Result consume(int slot) {
			if (player_.dead || slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ref ItemStack s = ref player_.inv.slots[slot];
			if (s.empty() || !rules_.item(s.item).isFood) return Result.no("You can't eat that");
			ItemDef d = rules_.item(s.item);
			ref Needs n = ref player_.needs;
			// Full: only if it would add nothing you're short of.
			bool wanted = d.food.thirst > 0 && n.thirst < 99.5f;
			for (int i = 0; i < kNutrients; ++i) wanted |= d.food.nutrients[i] > 0 && n.diet[i] < 95;
			if (n.hunger >= 99.5f && d.food.hunger > 0 && !wanted) return Result.no("You're full");
			// The same food again and again fills you less: water still quenches, and bad food is still bad.
			float v = d.food.nourishes() || d.food.hunger > 0 ? variety(s.item) : 1.0f;
			// Stale food is worth less, and spoiled food much less, and may make you ill (cooked, less likely).
			FreshStage stage = d.perishable() ? freshStage(s.fresh) : FreshStage.Fresh;
			float q = freshValue(stage);
			DietState before = dietState(n);
			n.hunger = G.min(100.0f, n.hunger + d.food.hunger * v * q);
			n.thirst = G.clamp(n.thirst + d.food.thirst, 0.0f, 100.0f);  // salty food makes you thirsty
			for (int i = 0; i < kNutrients; ++i)
				n.diet[i] = G.min(100.0f, n.diet[i] + d.food.nutrients[i] * v * q);
			// Bad food makes you ill, but never kills you outright.
			n.health = d.food.health < 0 ? G.max(1.0f, n.health + d.food.health) : G.min(100.0f, n.health + d.food.health * v * q);
			if (d.food.nourishes() || d.food.hunger > 0) addMeal(player_.fatigue, d.id, d.food.hunger, info_.difficulty);
			bool poisoned = false;
			if (stage == FreshStage.Spoiled && spoilageScale(info_.spoilage) > 0) {
				float chance = kPoisonChance * (d.cooked ? 0.5f : 1.0f);
				if (noise.unit(rollSeed(0xF00D5, rolls_++)) < chance) {
					poisoned = true;
					float secs = kSickMinSeconds + (float)noise.unit(rollSeed(0x51C4, rolls_++)) * (kSickMaxSeconds - kSickMinSeconds);
					player_.sick = G.max(player_.sick, secs);
					player_.retch = G.min(player_.retch > 0 ? player_.retch : 20.0f, 20.0f);
				}
			}
			// Drink: it warms you and goes to your head; past the top you're sick with it.
			string drunk = "";
			if (d.food.strength > 0) {
				float tipsyBefore = player_.tipsy;
				player_.tipsy = G.min(100.0f, player_.tipsy + d.food.strength * q);
				if (player_.tipsy >= 99.5f) {
					player_.tipsy = kDrunk;
					player_.sick = G.max(player_.sick, 60.0f);
					player_.retch = G.min(player_.retch > 0 ? player_.retch : 8.0f, 8.0f);
					drunk = ". That was one too many: you're sick with it";
				} else if (player_.tipsy >= kDrunk && tipsyBefore < kDrunk) {
					drunk = ". You're drunk: the ground sways and your hands are slow";
				} else if (player_.tipsy >= kTipsyLow && tipsyBefore < kTipsyLow) {
					drunk = ". It goes to your head: you're tipsy";
				} else {
					drunk = ". It warms you";
				}
			}
			ItemIndex ret = d.returns;
			string name = SWL.lowerName(d.name);
			bool ill = d.food.health < 0;
			if (--s.count <= 0) s = new ItemStack();
			if (ret != kNoItem && player_.inv.add(ret, 1) > 0) {
				player_.handOutput.items.TryGetValue(ret, out int had);
				player_.handOutput.items[ret] = had + 1;
			}
			string msg = (d.food.strength <= 0 && (d.food.hunger > 0 || d.food.nourishes() || d.melts()) ? "Ate " : "Drank ");
			if (stage == FreshStage.Stale) msg += "stale ";
			else if (stage == FreshStage.Spoiled) msg += "spoiled ";
			msg += name;
			if (stage != FreshStage.Fresh) msg += " (" + toStr((int)G.lround(q * 100)) + "% of its worth)";
			if (v <= 0.45f) msg += ". You're sick of " + name + ": it barely fills you. Eat something else for a while";
			else if (v < 0.99f) msg += " (" + toStr((int)G.lround(v * 100)) + "%: you've had a lot of it lately)";
			if (poisoned) msg += ". Your stomach turns: food poisoning";
			else if (ill) msg += ". You feel queasy";
			msg += drunk;
			if (d.food.thirst < 0) msg += ". It's salty: you're thirstier";
			DietState after = dietState(n);
			if (after.wellFed && !before.wellFed) msg += ". You're well fed";
			return Result.yes(msg);
		}

		// From water within reach.
		public Result drinkWater() {
			if (player_.dead) return Result.no("");
			// Water within reach: look in a small box around the player's feet and below.
			world.CellPos c = SWL.cellAt(player_.pos);
			for (long dy = 1; dy >= -6; --dy)
				for (long dx = -3; dx <= 3; ++dx)
					for (long dz = -3; dz <= 3; ++dz)
						if (terrain_.openWater(c.x + dx, c.y + dy, c.z + dz)) {
							ref Needs n = ref player_.needs;
							if (n.thirst >= 99.5f) return Result.no("You're not thirsty");
							n.thirst = G.min(100.0f, n.thirst + 25.0f);
							// Unboiled water is a gamble on harder settings.
							if (info_.difficulty == Difficulty.Demanding && noise.unit(rollSeed(0xD121C, rolls_++)) < 0.2) {
								n.health = G.max(1.0f, n.health - 10.0f);
								return Result.yes("You drank, but the water made you sick");
							}
							return Result.yes("You drank");
						}
			return Result.no(frozenNearby() ? "The water is frozen: cut a hole in the ice" : "No water nearby");
		}

		// Frozen water within reach, with no hole cut in it (so you know why you can't drink).
		public bool frozenNearby() {
			world.CellPos c = SWL.cellAt(player_.pos);
			for (long dx = -3; dx <= 3; ++dx)
				for (long dz = -3; dz <= 3; ++dz)
					if (terrain_.frozenOver(c.x + dx, c.z + dz) && terrain_.cell(c.x + dx, world.kIceY, c.z + dz) == world.Mat.Ice)
						return true;
			return false;
		}

		public Result fillPot(int slot) {
			if (player_.dead || slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ref ItemStack s = ref player_.inv.slots[slot];
			ItemIndex pot = rules_.findItem("pb:fired_pot"), full = rules_.findItem("pb:pot_of_water");
			if (s.empty() || s.item != pot || full == kNoItem) return Result.no("You need an empty fired pot");
			world.CellPos c = SWL.cellAt(player_.pos);
			bool water = false;
			for (long dy = 1; dy >= -6 && !water; --dy)
				for (long dx = -3; dx <= 3 && !water; ++dx)
					for (long dz = -3; dz <= 3 && !water; ++dz) water = terrain_.openWater(c.x + dx, c.y + dy, c.z + dz);
			if (!water) return Result.no(frozenNearby() ? "The water is frozen: cut a hole in the ice" : "No water nearby");
			if (--s.count <= 0) s = new ItemStack();
			if (player_.inv.add(full, 1) > 0) {
				player_.handOutput.items.TryGetValue(full, out int had);
				player_.handOutput.items[full] = had + 1;
			}
			return Result.yes("Filled a pot");
		}

		// ---- Food and storage -----------------------------------------------------------------------------------------

		// Food in your pack spoils at the air temperature where you stand. A container keeps it at the air temperature
		// blended towards the ground's by how buried it is: its middle at least 1 m below the ground, with 1 m of earth or
		// bricks over it, is a proper cellar.
		// An icebox (StationDef::insulation) keeps food at kIceboxC while it holds ice, which melts slowly; ice and snow in
		// your pack melt above freezing (ItemDef::melt).
		public Keeping packKeeping() => new Keeping(airTemperature(player_.pos), spoilageScale(info_.spoilage), 1);

		public Keeping keeping(Station s) {
			StationDef d = rules_.station(s.def);
			var k = new Keeping(storageTemperature(s), spoilageScale(info_.spoilage), d.dryKeep, d.insulation);
			k.iced = d.insulation > 0 && meltingPieces(s.items, rules_) > 0;
			return k;
		}

		public float storageTemperature(Station s) => storageTemperatureAt(s, time_, burial(s), underSky(s));

		float storageTemperatureAt(Station s, double t, float b, bool sky) {
			DVec3 c = stationCenter(s);
			float air = airTemperatureAt(c, t);
			if (sky) air += kSunWarmC * G.max(0.0f, (float)skyAt(t, daySeconds(), info_.seasonDays).sun.y);
			return b <= 0 ? air : air + b * (groundTemperatureAt(c, t) - air);
		}

		// Nothing over it, so the sun beats down on it by day (kSunWarmC warmer with the sun overhead). Any roof shades
		// it.
		public bool underSky(Station s) {
			world.CellPos lo = default, hi = default;
			stationBox(s.def, s.cell, s.rot, ref lo, ref hi);
			long x = lo.x + (hi.x - lo.x) / 2, z = lo.z + (hi.z - lo.z) / 2;
			int scan = (int)(24.0 / kPlateM);
			if (s.vessel != 0) {
				// Aboard: only the vessel's own deck or awning over it (a boat under a bridge is gone again soon).
				Vessel v = vessel(s.vessel);
				var aboveV = new TickBox(new IVec3(x * kTicksPerStud, hi.y * kTicksPerPlate, z * kTicksPerStud),
				                         new IVec3((x + 1) * kTicksPerStud, (hi.y + scan) * kTicksPerPlate, (z + 1) * kTicksPerStud));
				return v == null || !v.scene().solidIn(aboveV);
			}
			for (int k = 0; k < scan; ++k)
				if (terrain_.solid(x, hi.y + k, z)) return false;
			var above = new TickBox(new IVec3(x * kTicksPerStud, hi.y * kTicksPerPlate, z * kTicksPerStud),
			                        new IVec3((x + 1) * kTicksPerStud, (hi.y + scan) * kTicksPerPlate, (z + 1) * kTicksPerStud));
			return !scene_.solidIn(above);
		}

		// 0 out in the open .. 1 a proper cellar: being below the ground counts for half, earth or bricks over it for the
		// rest.
		public float burial(Station s) {
			if (s.vessel != 0) return 0;  // afloat: never a cellar
			world.CellPos lo = default, hi = default;
			stationBox(s.def, s.cell, s.rot, ref lo, ref hi);
			long x = lo.x + (hi.x - lo.x) / 2, z = lo.z + (hi.z - lo.z) / 2;
			// How far its middle is below the ground as it was made (a hill counts: a tunnel into one is a cellar).
			double middle = ((double)lo.y + (double)hi.y) * 0.5 * kPlateM;
			double depth = (double)terrain_.column(x, z).height * kPlateM - middle;
			if (depth <= 0) return 0;
			// Earth or bricks straight over it, up to a few metres: a cellar room's air doesn't count, its roof does.
			int need = (int)G.ceil(kCellarCoverM / kPlateM);
			int scan = (int)(6.0 / kPlateM);
			int solid = 0;
			for (int k = 0; k < scan && solid < need; ++k) {
				long y = hi.y + k;
				if (terrain_.solid(x, y, z) || scene_.solidIn(SWL.cellTicks(new world.CellPos(x, y, z)))) ++solid;
			}
			float cover = (float)solid / (float)need;
			return (float)G.clamp(depth / kCellarDepthM, 0.0, 1.0) * (0.5f + 0.5f * G.min(1.0f, cover));
		}

		public ItemStack[] contents(uint id) {
			Station s = station(id);
			return s != null && rules_.station(s.def).container() ? s.items : null;
		}

		void spoilTray(Tray t, Keeping k, double days) {
			var rotted = new List<(ItemIndex item, int n)>();
			int pieces = 0;
			foreach (var kv in t.items)
				if (rules_.item(kv.Key).melts()) pieces += kv.Value;
			foreach (var kv in t.items) {
				ItemDef d = rules_.item(kv.Key);
				if (!d.wastes()) continue;
				float f = t.freshOf(kv.Key) - (d.melts() ? meltLoss(d, k, days, pieces) : freshLoss(d, k, days));
				if (f > 0) {
					t.fresh[kv.Key] = f;
				} else {
					rotted.Add((kv.Key, kv.Value));
				}
			}
			foreach (var (item, n) in rotted) {
				t.items.Remove(item);
				t.fresh.Remove(item);
				ItemIndex r = rules_.item(item).rotsTo;
				if (r != kNoItem) t.add(r, n);  // (melted: gone)
			}
		}

		// Brings a container's (or a station tray's) food up to now, as if it had been ticking all along.
		public void catchUp(uint id) {
			Station s = stationMut(id);
			if (s != null) catchUp(s);
		}

		void catchUp(Station s) {
			double from = s.updated;
			s.updated = time_;
			float scale = spoilageScale(info_.spoilage);
			if (time_ <= from || scale <= 0) return;
			bool food = false;
			foreach (ItemStack it in s.items) food |= !it.empty() && rules_.item(it.item).wastes();
			foreach (var kv in s.output.items) food |= rules_.item(kv.Key).wastes();
			if (!food) return;
			// A step at a time through the day and the seasons (a long gap, when the world was asleep, still sees winter).
			StationDef d = rules_.station(s.def);
			float b = burial(s);
			bool sky = underSky(s);
			double step = daySeconds() / 8;
			for (double t = from; t < time_;) {
				double dt = G.min(step, time_ - t);
				var k = new Keeping(storageTemperatureAt(s, t + dt * 0.5, b, sky), scale, d.dryKeep, d.insulation);
				double days = dt / daySeconds();
				spoilStacks(s.items, rules_, k, days);
				k.dryKeep = 1;
				k.insulation = 0;
				spoilTray(s.output, k, days);
				t += dt;
			}
		}

		void spoil(float dt) {
			packSpoil_ += dt;
			if (packSpoil_ >= 1) {
				double days = (double)packSpoil_ / daySeconds();
				packSpoil_ = 0;
				if (spoilageScale(info_.spoilage) > 0) {
					Keeping k = packKeeping();
					int melted = 0;
					int rotted = spoilStacks(player_.inv.slots, rules_, k, days, ref melted);
					spoilTray(player_.handOutput, k, days);
					if (rotted > 0) notices_.Add(new life.Notice(0, "Food in your pack has rotted", true));
					if (melted > 0) notices_.Add(new life.Notice(0, "The ice in your pack has melted", true));
				}
			}
			containerSpoil_ += dt;
			if (containerSpoil_ >= kCatchUpSeconds) {
				containerSpoil_ = 0;
				foreach (Station s in stations_) catchUp(s);
			}
		}

		// Moving things between your pack and a container in reach. count 0: the whole stack.
		public Result store(uint id, int slot, int count = 0) {
			if (player_.dead) return Result.no("");
			Station s = stationMut(id);
			if (s == null || !rules_.station(s.def).container()) return Result.no("Nothing to put things in");
			if (!inReach(stationCenter(s))) return Result.no("Too far away");
			if (slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ref ItemStack st = ref player_.inv.slots[slot];
			if (st.empty()) return Result.no("");
			catchUp(s);
			int n = count <= 0 ? st.count : G.min(count, st.count);
			int moved = n - addToStacks(s.items, rules_, st.item, n, st.durability, st.fresh);
			if (moved <= 0) return Result.no("It's full");
			string name = rules_.item(st.item).name;
			st.count -= moved;
			if (st.count <= 0) st = new ItemStack();
			return Result.yes("Put away " + toStr(moved) + " " + SWL.lowerName(name));
		}

		public Result retrieve(uint id, int slot, int count = 0) {
			if (player_.dead) return Result.no("");
			Station s = stationMut(id);
			if (s == null || !rules_.station(s.def).container()) return Result.no("Nothing there");
			if (!inReach(stationCenter(s))) return Result.no("Too far away");
			if (slot < 0 || slot >= s.items.Length) return Result.no("");
			catchUp(s);
			ref ItemStack st = ref s.items[slot];
			if (st.empty()) return Result.no("");
			int n = count <= 0 ? st.count : G.min(count, st.count);
			int moved = n - player_.inv.add(st.item, n, st.durability, st.fresh);
			if (moved <= 0) return Result.no("Your pack is full");
			string name = rules_.item(st.item).name;
			st.count -= moved;
			if (st.count <= 0) st = new ItemStack();
			return Result.yes("Took " + toStr(moved) + " " + SWL.lowerName(name));
		}

		public Result storeAll(uint id, bool foodOnly) {
			if (player_.dead) return Result.no("");
			Station s = stationMut(id);
			if (s == null || !rules_.station(s.def).container()) return Result.no("Nothing to put things in");
			if (!inReach(stationCenter(s))) return Result.no("Too far away");
			catchUp(s);
			// Food from anywhere in the pack; everything else only from below the hotbar, so tools stay in hand.
			int moved = 0;
			bool full = false;
			for (int i = 0; i < Inventory.kSlots; ++i) {
				ref ItemStack st = ref player_.inv.slots[i];
				if (st.empty()) continue;
				bool food = rules_.item(st.item).wastes();  // food, and ice for an icebox
				if (foodOnly ? !food : (i < Inventory.kHotbar && !food)) continue;
				int n = st.count - addToStacks(s.items, rules_, st.item, st.count, st.durability, st.fresh);
				full |= n < st.count;
				moved += n;
				st.count -= n;
				if (st.count <= 0) st = new ItemStack();
			}
			if (moved == 0) return Result.no(full ? "It's full" : foodOnly ? "You have no food that spoils" : "Nothing to put away");
			return Result.yes("Put away " + toStr(moved) + (full ? "; it's full" : ""));
		}

		public Result takeAll(uint id) {
			if (player_.dead) return Result.no("");
			Station s = stationMut(id);
			if (s == null || !rules_.station(s.def).container()) return Result.no("Nothing there");
			if (!inReach(stationCenter(s))) return Result.no("Too far away");
			catchUp(s);
			int moved = 0;
			bool left = false;
			for (int i = 0; i < s.items.Length; ++i) {
				ref ItemStack st = ref s.items[i];
				if (st.empty()) continue;
				int n = st.count - player_.inv.add(st.item, st.count, st.durability, st.fresh);
				moved += n;
				st.count -= n;
				if (st.count <= 0) st = new ItemStack();
				else left = true;
			}
			if (moved == 0) return Result.no(left ? "Your pack is full" : "It's empty");
			return Result.yes("Took " + toStr(moved) + (left ? "; your pack is full" : ""));
		}

		public Result moveInContainer(uint id, int from, int to) {
			Station s = stationMut(id);
			if (s == null || !rules_.station(s.def).container()) return Result.no("Nothing there");
			if (from < 0 || to < 0 || from >= s.items.Length || to >= s.items.Length) return Result.no("");
			moveStack(s.items, from, s.items, to, rules_);
			return Result.yes();
		}

		// ---- Building -------------------------------------------------------------------------------------------------

		public Result canPlacePart(PartInstance p) {
			if (player_.dead) return Result.no("");
			if (p.def >= rules_.parts().parts().Count) return Result.no("Unknown part");
			if (player_.inv.partCount(p.def, p.material) < 1) return Result.no("You have none of those");
			PartInstance q = p;
			q.id = scene_.nextId();
			var pl = new Placement();
			pl.def = q.def;
			pl.frame = q.frame;
			pl.pos = q.pos;
			pl.rot = q.rot;
			PlacementResult res = scene_.evaluate(pl);
			if (!res.valid) return Result.no(res.reason.Length == 0 ? "It doesn't fit there" : res.reason);
			TickBox b = scene_.worldBounds(q);
			var c = new DVec3((b.min.x + b.max.x) * 0.5 * kTickM, (b.min.y + b.max.y) * 0.5 * kTickM, (b.min.z + b.max.z) * 0.5 * kTickM);
			if (!inReach(c)) return Result.no("Too far away");
			var plo = new DVec3(player_.pos.x - kPlayerWidth / 2, player_.pos.y + 0.05, player_.pos.z - kPlayerWidth / 2);
			var phi = new DVec3(player_.pos.x + kPlayerWidth / 2, player_.pos.y + kPlayerHeight, player_.pos.z + kPlayerWidth / 2);
			if (plo.x < b.max.x * kTickM && b.min.x * kTickM < phi.x && plo.y < b.max.y * kTickM && b.min.y * kTickM < phi.y &&
			    plo.z < b.max.z * kTickM && b.min.z * kTickM < phi.z)
				return Result.no("You're standing there");
			return Result.yes();
		}

		// Takes the part from the bin; p.id is assigned.
		public Result placePart(PartInstance p) {
			Result r = canPlacePart(p);
			if (!r.ok) return r;
			p.id = scene_.allocateId();
			string reason = "";
			if (!scene_.addPart(p, new PlacementOptions(), ref reason)) return Result.no(reason);
			player_.inv.removePart(p.def, p.material);
			scene_.takeEvents();
			return Result.yes();
		}

		public Result dismantle(PartId id) {
			if (player_.dead) return Result.no("");
			PartInstance? found = scene_.find(id);
			if (found == null) return Result.no("Nothing there");
			TickBox b = scene_.worldBounds(found.Value);
			if (!inReach(new DVec3((b.min.x + b.max.x) * 0.5 * kTickM, (b.min.y + b.max.y) * 0.5 * kTickM, (b.min.z + b.max.z) * 0.5 * kTickM)))
				return Result.no("Too far away");
			var removed = new PartInstance();
			if (!scene_.removePart(id, ref removed)) return Result.no("Nothing there");
			scene_.takeEvents();
			player_.inv.addPart(removed.def, removed.material);
			return Result.yes("+ 1 " + rules_.parts().part(removed.def).name);
		}

		// ---- Wildlife -------------------------------------------------------------------------------------------------

		// The world as animals see it.
		sealed class WorldHabitat : life.Habitat {
			public WorldHabitat(SurvivalWorld w) { w_ = w; }

			public void forget() { features_.Clear(); }
			public void forgetChunk(ulong key) { features_.Remove(key); }

			List<world.Feature> features(long cx, long cz) {
				ulong key = world.chunkKey(cx, cz);
				if (features_.TryGetValue(key, out var have)) return have;
				if (features_.Count > 512) features_.Clear();
				var fs = new List<world.Feature>();
				w_.standingFeatures(cx, cz, fs);
				return features_[key] = fs;
			}

			public override double groundY(double x, double z) =>
				(double)w_.terrain_.surfaceY((long)G.floor(x / SWL.kCellM), (long)G.floor(z / SWL.kCellM)) * kPlateM;

			public override bool water(double x, double z) {
				long cx = (long)G.floor(x / SWL.kCellM), cz = (long)G.floor(z / SWL.kCellM);
				return w_.terrain_.water(cx, w_.terrain_.surfaceY(cx, cz), cz);
			}

			public override world.Biome biome(double x, double z) =>
				w_.terrain_.column((long)G.floor(x / SWL.kCellM), (long)G.floor(z / SWL.kCellM)).biome;

			public override bool blocked(DVec3 lo, DVec3 hi) {
				var box = new TickBox(new IVec3((long)G.floor(lo.x / kTickM), (long)G.floor(lo.y / kTickM), (long)G.floor(lo.z / kTickM)),
				                      new IVec3((long)G.ceil(hi.x / kTickM), (long)G.ceil(hi.y / kTickM), (long)G.ceil(hi.z / kTickM)));
				if (w_.scene_.solidIn(box) || w_.boxHitsStation(box)) return true;
				// Tree trunks and boulders.
				double chunkM = world.kChunkCells * SWL.kCellM;
				for (long cx = (long)G.floor((lo.x - 1) / chunkM); cx <= (long)G.floor((hi.x + 1) / chunkM); ++cx)
					for (long cz = (long)G.floor((lo.z - 1) / chunkM); cz <= (long)G.floor((hi.z + 1) / chunkM); ++cz)
						foreach (world.Feature f in features(cx, cz)) {
							world.FeatureDef d = w_.features_.def(f.def);
							if (d.radius <= 0) continue;
							double r = d.radius * f.scale * (d.height < 2.0f ? 0.8 : 1.0);
							double h = d.height < 2.0f ? d.height * f.scale : 3.0;
							if (f.x + r > lo.x && f.x - r < hi.x && f.z + r > lo.z && f.z - r < hi.z && f.y + h > lo.y && f.y < hi.y) return true;
						}
				return false;
			}

			public override bool findPerch(DVec3 near, double radius, ref DVec3 at) {
				// The top of the nearest tall tree, or the roof of a build if one stands nearer.
				double chunkM = world.kChunkCells * SWL.kCellM;
				double best = radius;
				bool found = false;
				for (long cx = (long)G.floor((near.x - radius) / chunkM); cx <= (long)G.floor((near.x + radius) / chunkM); ++cx)
					for (long cz = (long)G.floor((near.z - radius) / chunkM); cz <= (long)G.floor((near.z + radius) / chunkM); ++cz)
						foreach (world.Feature f in features(cx, cz)) {
							world.FeatureDef d = w_.features_.def(f.def);
							if (!startsWith(d.id, "tree_") && !startsWith(d.id, "apple_") && d.id != "peach_tree" && d.id != "orange_tree") continue;
							if (d.height * f.scale < 2.5f) continue;
							double dd = G.hypot(f.x - near.x, f.z - near.z);
							if (dd < best) {
								best = dd;
								at = new DVec3(f.x, f.y + (double)d.height * f.scale * 0.88, f.z);
								found = true;
							}
						}
				// Rooftops: a few spots probed for the highest built thing well above the ground.
				if (w_.scene_.partCount() > 0) {
					ulong h = noise.mix64((ulong)G.llround(near.x * 7 + near.z * 13));
					for (int t = 0; t < 6; ++t) {
						h = noise.mix64(h);
						double a = noise.unit(h) * 6.2831853, r = noise.unit(noise.mix64(h ^ 0x55)) * radius;
						double x = near.x + G.sin(a) * r, z = near.z + G.cos(a) * r;
						double ground = groundY(x, z);
						var box = new TickBox(new IVec3((long)G.floor((x - 0.3) / kTickM), (long)G.floor((ground + 1.8) / kTickM), (long)G.floor((z - 0.3) / kTickM)),
						                      new IVec3((long)G.ceil((x + 0.3) / kTickM), (long)G.ceil((ground + 40) / kTickM), (long)G.ceil((z + 0.3) / kTickM)));
						long top = 0;
						if (!w_.scene_.solidIn(box, ref top)) continue;
						double dd = G.hypot(x - near.x, z - near.z);
						if (dd < best) {
							best = dd;
							at = new DVec3(x, (double)top * kTickM, z);
							found = true;
						}
					}
				}
				return found;
			}

			public override bool findFood(Food food, DVec3 near, double radius, ref DVec3 at) {
				double chunkM = world.kChunkCells * SWL.kCellM;
				double best = radius;
				bool found = false;
				for (long cx = (long)G.floor((near.x - radius) / chunkM); cx <= (long)G.floor((near.x + radius) / chunkM); ++cx)
					for (long cz = (long)G.floor((near.z - radius) / chunkM); cz <= (long)G.floor((near.z + radius) / chunkM); ++cz)
						foreach (world.Feature f in features(cx, cz)) {
							world.FeatureDef d = w_.features_.def(f.def);
							bool ok = food == Food.Bush ? d.id == "berry_bush" : startsWith(d.id, "tree_") && d.height * f.scale >= 3.5f;
							if (!ok) continue;
							double dd = G.hypot(f.x - near.x, f.z - near.z);
							if (dd < best) {
								best = dd;
								at = new DVec3(f.x, f.y, f.z);
								found = true;
							}
						}
				return found;
			}

			// The sea (and every lake) lies at y = 0.
			public override double waterY(double x, double z) => 0.0;

			readonly SurvivalWorld w_;
			readonly Dictionary<ulong, List<world.Feature>> features_ = new();
		}

		// Strike an animal with what's in your hand, along a ray from your eye.
		public Result canStrike(uint id, DVec3 eye, DVec3 dir) {
			if (player_.dead || life_ == null) return Result.no("");
			life.Creature c = life_.find(id);
			if (c == null || !c.alive()) return Result.no("Nothing there");
			if (c.tame) return Result.no("That's " + c.name + ", your " + SWL.lowerName(life_.species().def(c.species).name));
			if (player_.blocking) return Result.no("Lower your shield to strike");
			ItemStack hand = player_.inv.slots[player_.hotbar];
			WeaponStats w = rules_.weapon(hand.empty() ? kNoItem : hand.item);
			uint got = 0;
			double t = 0;
			if (!life_.raycast(eye, dir, w.reach, false, ref got, ref t) || got != id) return Result.no("Too far away");
			if (player_.swing > 0) return Result.no("");
			return Result.yes(life_.species().def(c.species).name);
		}

		public Result strike(uint id, DVec3 eye, DVec3 dir) {
			Result r = canStrike(id, eye, dir);
			if (!r.ok) return r;
			life.Creature c = life_.find(id);
			life.SpeciesDef sd = life_.species().def(c.species);
			int slot = player_.hotbar;
			ItemStack hand = player_.inv.slots[slot];
			WeaponStats w = rules_.weapon(hand.empty() ? kNoItem : hand.item);
			float @base = w.damage;
			if (player_.needs.stamina < 5) @base *= 0.6f;  // tired
			@base *= dietState(player_.needs).strike;      // short of protein
			float dmg = @base;
			// A sleeping or resting animal doesn't see it coming.
			if (c.mode == Life.Mode.Sleep || c.mode == Life.Mode.Rest) dmg *= 2;
			// A spear set against a charge: it runs onto the point.
			bool charging = c.mode == Life.Mode.Chase && c.target == Life.kPlayer && c.speed > 2;
			if (charging) dmg *= w.charge;
			uint got = 0;
			double t = 0;
			life_.raycast(eye, dir, w.reach, false, ref got, ref t);
			var point = new DVec3(eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t);
			life.Clock clock = this.clock();
			life_.hit(id, dmg, w.type, point, dir, clock);
			if (w.stagger > 0) life_.stagger(id, w.stagger);  // no-op if it died
			// A sweeping blade catches others in the arc in front of you.
			if (w.sweep > 0) {
				double fl = G.hypot(dir.x, dir.z);
				var caught = new List<uint>();
				foreach (life.Creature o in life_.creatures()) {
					if (o.id == id || !o.alive() || o.tame || o.mode == Life.Mode.Burrowed || fl < 1e-6) continue;
					DVec3 oc = life_.center(o);
					double dx = oc.x - eye.x, dz = oc.z - eye.z, d = G.hypot(dx, dz);
					double reach = w.reach + life_.species().def(o.species).length * o.scale * 0.5;
					if (d > reach || d < 1e-6 || G.abs(oc.y - eye.y) > 2.5) continue;
					if ((dx * dir.x + dz * dir.z) / (d * fl) < 0.5) continue;  // within 60 degrees either side
					caught.Add(o.id);
				}
				foreach (uint o in caught) life_.hit(o, @base * w.sweep, w.type, life_.center(life_.find(o)), dir, clock);
			}
			player_.swing = w.swing;
			player_.needs.stamina = G.max(0.0f, player_.needs.stamina - w.stamina);
			r.message = charging && w.charge > 1.01f ? "It ran onto your " + (hand.empty() ? "fist" : rules_.item(hand.item).tool.kind) + ". " : "";
			if (!hand.empty() && rules_.item(hand.item).isTool) {
				string kind = rules_.item(hand.item).tool.kind;
				if (player_.inv.wear(slot, wearAmount())) r.message = "Your " + kind + " broke! ";
			}
			foreach (life.HitEvent h in life_.takeHits()) {
				if (h.killed && h.attacker == Life.kPlayer) {
					life.Creature v = life_.find(h.victim);
					if (v != null) {
						r.message += (h.victim == id ? "" : " ") + "You killed the " +
						             SWL.lowerName(h.victim == id ? sd.name : life_.species().def(v.species).name) + ".";
						string up = gainSkill(Skill.Survival, 8);
						if (up.Length > 0) r.message += " " + up;
					}
				}
				hits_.Add(h);
			}
			return r;
		}

		// ---- Ranged weapons -------------------------------------------------------------------------------------------

		// The pack slot of the best ammo for what's in hand; -1: none.
		public int ammoSlot() {
			ItemStack hand = player_.inv.slots[player_.hotbar];
			if (hand.empty()) return -1;
			WeaponStats w = rules_.weapon(hand.item);
			if (!w.ranged) return -1;
			// Something thrown (javelins) throws the stack in your hand first.
			if (rules_.item(hand.item).isAmmo && rules_.item(hand.item).ammo.kind == w.ammo) return player_.hotbar;
			int best = -1;
			float bestDamage = -1;
			for (int i = 0; i < Inventory.kSlots; ++i) {
				ItemStack s = player_.inv.slots[i];
				if (s.empty()) continue;
				ItemDef d = rules_.item(s.item);
				if (d.isAmmo && d.ammo.kind == w.ammo && d.ammo.damage > bestDamage) {
					best = i;
					bestDamage = d.ammo.damage;
				}
			}
			return best;
		}

		// Ranged weapons (bow, sling): hold to draw, let go to shoot along `dir` from `eye`. A longer draw shoots harder
		// and further, up to full draw. Shots fly under gravity and hit animals, the ground and anything built.
		// A ranged weapon in hand, something to shoot, ready.
		public Result canDraw() {
			if (player_.dead) return Result.no("");
			ItemStack hand = player_.inv.slots[player_.hotbar];
			if (hand.empty()) return Result.no("");
			WeaponStats w = rules_.weapon(hand.item);
			if (!w.ranged) return Result.no("");
			if (ammoSlot() < 0) return Result.no(w.ammo == "arrow" ? "No arrows" : w.ammo == "shot" ? "No stones to sling" : "Nothing to shoot");
			if (player_.swing > 0 && player_.draw < 0) return Result.no("");
			if (player_.blocking) return Result.no("Lower your shield to shoot");
			return Result.yes("");
		}

		// Keep drawing (starts a draw if there is none).
		public Result drawWeapon(float dt) {
			Result r = canDraw();
			if (!r.ok) {
				player_.draw = -1;
				return r;
			}
			WeaponStats w = rules_.weapon(player_.inv.slots[player_.hotbar].item);
			// Tired arms draw slower.
			float rate = (player_.needs.stamina < 5 ? 0.6f : dietState(player_.needs).work) * tipsyWork(player_.tipsy);
			player_.draw = G.min(G.max(0.0f, player_.draw) + dt * rate, w.draw * 4);
			return r;
		}

		// 0..1 of a full draw; 0 when not drawing.
		public float drawFraction() {
			if (player_.draw < 0) return 0;
			ItemStack hand = player_.inv.slots[player_.hotbar];
			if (hand.empty()) return 0;
			WeaponStats w = rules_.weapon(hand.item);
			return w.ranged ? G.clamp(player_.draw / w.draw, 0.0f, 1.0f) : 0.0f;
		}

		// Shoot what's drawn.
		public Result loose(DVec3 eye, DVec3 dir) {
			float f = drawFraction();
			if (player_.draw < 0) return Result.no("");
			Result can = canDraw();
			player_.draw = -1;
			if (!can.ok) return can;
			if (f < 0.2f) return Result.no("Draw it back further: hold the button");
			int slot = player_.hotbar;
			WeaponStats w = rules_.weapon(player_.inv.slots[slot].item);
			int @as = ammoSlot();
			ref ItemStack a = ref player_.inv.slots[@as];
			AmmoInfo ai = rules_.item(a.item).ammo;
			var p = new Projectile();
			p.id = nextProjectile_++;
			p.ammo = a.item;
			p.type = ai.type;
			p.stagger = ai.stagger * f;
			float dmg = ai.damage * w.power * (0.25f + 0.75f * f);
			if (player_.needs.stamina < 5) dmg *= 0.6f;
			dmg *= dietState(player_.needs).strike;
			p.damage = dmg;
			double len = G.sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
			DVec3 d = len > 1e-9 ? new DVec3(dir.x / len, dir.y / len, dir.z / len) : new DVec3(0, 0, 1);
			double speed = w.launch * (0.4 + 0.6 * f);
			p.pos = new DVec3(eye.x + d.x * 0.4, eye.y + d.y * 0.4, eye.z + d.z * 0.4);
			p.vel = new DVec3(d.x * speed, d.y * speed, d.z * speed);
			projectiles_.Add(p);
			if (--a.count <= 0) a = new ItemStack();
			player_.swing = 0.25f;
			player_.needs.stamina = G.max(0.0f, player_.needs.stamina - w.stamina);
			Result r = Result.yes("");
			// Thrown weapons are their own ammo: nothing in hand to wear (and it may be gone, if that was the last one).
			if (@as == slot || player_.inv.slots[slot].empty() || rules_.item(player_.inv.slots[slot].item).isAmmo)
				return r;
			string kind = rules_.item(player_.inv.slots[slot].item).tool.kind;
			if (player_.inv.wear(slot, wearAmount())) r.message = "Your " + kind + " broke!";
			return r;
		}

		// Spent shots lying whole: aim at one (nearest along the ray, within maxT) and pick it up.
		public uint raycastProjectile(DVec3 o, DVec3 d, double maxT, ref double tOut) {
			uint best = 0;
			double bt = maxT;
			foreach (Projectile p in projectiles_) {
				if (!p.landed || !p.keep) continue;
				// A sphere around the visible part: an arrow stands up out of the ground, back along its flight.
				double vl = G.sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y + p.vel.z * p.vel.z);
				bool longOne = rules_.item(p.ammo).ammo.kind != "shot";
				double back = longOne && vl > 1e-6 ? 0.45 : 0.0, rad = longOne ? 0.4 : 0.25;
				var c = new DVec3(p.pos.x - p.vel.x / G.max(vl, 1e-6) * back, p.pos.y - p.vel.y / G.max(vl, 1e-6) * back + 0.05,
				                  p.pos.z - p.vel.z / G.max(vl, 1e-6) * back);
				var oc = new DVec3(c.x - o.x, c.y - o.y, c.z - o.z);
				double along = oc.x * d.x + oc.y * d.y + oc.z * d.z;
				if (along < 0 || along > bt + rad) continue;
				double dd = oc.x * oc.x + oc.y * oc.y + oc.z * oc.z - along * along;
				if (dd > rad * rad) continue;
				double t = G.max(0.0, along - G.sqrt(rad * rad - dd));
				if (t < bt) {
					bt = t;
					best = p.id;
				}
			}
			tOut = bt;
			return best;
		}

		public Result pickUp(uint id) {
			if (player_.dead) return Result.no("");
			for (int i = 0; i < projectiles_.Count; ++i) {
				Projectile p = projectiles_[i];
				if (p.id != id || !p.landed || !p.keep) continue;
				if (!inReach(p.pos)) return Result.no("Too far away");
				if (player_.inv.add(p.ammo, 1) > 0) return Result.no("Your pack is full");
				string name = SWL.lowerName(rules_.item(p.ammo).name);
				projectiles_.RemoveAt(i);
				return Result.yes("Picked up a " + name);
			}
			return Result.no("");
		}

		// Arrows, darts and javelins stuck in an animal: you get them back when you butcher it.
		public int lodgedIn(uint creature) {
			int n = 0;
			if (lodged_.TryGetValue(creature, out var m))
				foreach (var kv in m) n += kv.Value;
			return n;
		}

		void updateProjectiles(float dt) {
			// Forget what was lodged in animals that are gone.
			if (life_ != null && lodged_.Count > 0) lodged_.eraseWhere((k, v) => life_.find(k) == null);
			life.Clock clock = this.clock();
			for (int i = 0; i < projectiles_.Count;) {
				Projectile p = projectiles_[i];
				p.age += dt;
				if (p.landed) {
					bool gone = p.age > (p.keep ? kLandedSeconds : 2.0f);
					// Walk over a whole one to pick it up.
					if (!gone && p.keep && !player_.dead) {
						double dx = p.pos.x - player_.pos.x, dz = p.pos.z - player_.pos.z, dy = p.pos.y - player_.pos.y;
						if (dx * dx + dz * dz < kPickupRange * kPickupRange && dy > -1.0 && dy < 2.5 && player_.inv.add(p.ammo, 1) == 0)
							gone = true;
					}
					if (gone) projectiles_.RemoveAt(i);
					else ++i;
					continue;
				}
				ItemDef ad = rules_.item(p.ammo);
				void land(DVec3 at) {
					p.landed = true;
					p.age = 0;
					p.pos = at;
					p.keep = noise.unit(rollSeed(0xA770, rolls_++)) < ad.ammo.recover;
				}
				// Move in short steps, checking animals, the ground and built parts along each.
				double speed = G.sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y + p.vel.z * p.vel.z);
				int steps = G.max(1, (int)G.ceil(speed * dt / 0.5));
				float h = dt / (float)steps;
				for (int s = 0; s < steps && !p.landed; ++s) {
					var next = new DVec3(p.pos.x + p.vel.x * h, p.pos.y + p.vel.y * h, p.pos.z + p.vel.z * h);
					var seg = new DVec3(next.x - p.pos.x, next.y - p.pos.y, next.z - p.pos.z);
					double len = G.sqrt(seg.x * seg.x + seg.y * seg.y + seg.z * seg.z);
					if (len < 1e-9) break;
					var dn = new DVec3(seg.x / len, seg.y / len, seg.z / len);
					double best = len + 1;
					// The ground: march in small steps.
					for (double t = 0; t <= len; t += 0.08) {
						var q = new DVec3(p.pos.x + dn.x * t, p.pos.y + dn.y * t, p.pos.z + dn.z * t);
						world.CellPos c = SWL.cellAt(q);
						if (terrain_.solid(c.x, c.y, c.z)) {
							best = t;
							break;
						}
					}
					var rh = new RayHit();
					if (scene_.partCount() > 0 && scene_.raycast(new DVec3(p.pos.x / kTickM, p.pos.y / kTickM, p.pos.z / kTickM), dn, ref rh, null, best / kTickM) &&
					    rh.part != kGround && rh.t * kTickM < best)
						best = rh.t * kTickM;
					uint cid = 0;
					double ct = 0;
					bool hitAnimal = life_ != null && life_.raycast(p.pos, dn, G.min(best, len), false, ref cid, ref ct);
					if (hitAnimal) {
						var at = new DVec3(p.pos.x + dn.x * ct, p.pos.y + dn.y * ct, p.pos.z + dn.z * ct);
						life.Creature c = life_.find(cid);
						if (c != null && !c.tame) {
							float dmg = p.damage;
							if (c.mode == Life.Mode.Sleep || c.mode == Life.Mode.Rest) dmg *= 2;  // never saw it coming
							string name = SWL.lowerName(life_.species().def(c.species).name);
							life_.hit(cid, dmg, p.type, at, dn, clock);
							if (p.stagger > 0) life_.stagger(cid, p.stagger);
							foreach (life.HitEvent e in life_.takeHits()) {
								if (e.killed && e.victim == cid) {
									notices_.Add(new life.Notice(cid, "You killed the " + name + ".", true));
									string up = gainSkill(Skill.Survival, 8);
									if (up.Length > 0) notices_.Add(new life.Notice(cid, up, true));
								}
								hits_.Add(e);
							}
						}
						if (c != null && !c.tame) {
							// Whole ones stay in the animal, to be had back when it's butchered; broken ones are gone.
							if (noise.unit(rollSeed(0xA770, rolls_++)) < ad.ammo.recover) {
								if (!lodged_.TryGetValue(cid, out var m)) {
									m = new SortedDictionary<ItemIndex, int>();
									lodged_[cid] = m;
								}
								m.TryGetValue(p.ammo, out int had);
								m[p.ammo] = had + 1;
							}
							p.landed = true;
							p.keep = false;
							p.age = kLandedSeconds;  // gone at once
							break;
						}
						// Your own animal: it bounces off and falls.
						world.CellPos cc = SWL.cellAt(at);
						land(new DVec3(at.x, G.min(at.y, (double)terrain_.surfaceY(cc.x, cc.z) * kPlateM + 0.05), at.z));
						break;
					}
					if (best <= len) {
						land(new DVec3(p.pos.x + dn.x * G.max(0.0, best - 0.05), p.pos.y + dn.y * G.max(0.0, best - 0.05),
						               p.pos.z + dn.z * G.max(0.0, best - 0.05)));
						break;
					}
					p.pos = next;
					p.vel.y -= kGravity * h;
				}
				if (!p.landed && (p.age > 12 || p.pos.y < -64)) projectiles_.RemoveAt(i);
				else ++i;
			}
		}

		// Butcher a carcass (needs a knife) for meat, hide and bone.
		public Result canButcher(uint id) {
			float s = 0;
			return canButcher(id, ref s);
		}

		public Result canButcher(uint id, ref float seconds) {
			if (player_.dead || life_ == null) return Result.no("");
			life.Creature c = life_.find(id);
			if (c == null || c.alive()) return Result.no("");
			life.SpeciesDef sd = life_.species().def(c.species);
			if (!inReach(life_.center(c))) return Result.no("Too far away");
			int knife = player_.inv.bestTool("knife");
			if (knife < 0) return Result.no("Needs a knife to butcher");
			float s = sd.butcherSeconds / rules_.item(player_.inv.slots[knife].item).tool.speed;
			seconds = s;
			return Result.yes("Dead " + SWL.lowerName(sd.name) + " (" + SWL.fmtSeconds(s) + ")");
		}

		public Result butcher(uint id) {
			Result r = canButcher(id);
			if (!r.ok) return r;
			life.Creature c = life_.find(id);
			life.SpeciesDef sd = life_.species().def(c.species);
			int knife = player_.inv.bestTool("knife");
			r.message = player_.inv.wear(knife, wearAmount()) ? "Your knife broke! " : "";
			string got = "";
			for (int i = 0; i < sd.drops.Count; ++i) {
				life.SpeciesDrop dr = sd.drops[i];
				ItemIndex item = rules_.findItem(dr.item);
				if (item == kNoItem) continue;
				ulong h = rollSeed((ulong)id ^ ((ulong)i << 56) ^ 0xB07C4E5ul, rolls_);
				int n = dr.min + (int)(noise.unit(h) * (double)(dr.max - dr.min + 1));
				n = G.clamp(n, dr.min, dr.max);
				if (c.young) n = G.max(dr.min > 0 ? 1 : 0, n / 2);
				if (n <= 0) continue;
				int over = player_.inv.add(item, n);
				if (over > 0) {
					player_.handOutput.items.TryGetValue(item, out int had);
					player_.handOutput.items[item] = had + over;
				}
				if (got.Length > 0) got += ", ";
				got += toStr(n) + " " + rules_.item(item).name;
			}
			++rolls_;
			if (lodged_.TryGetValue(id, out var lodged)) {
				foreach (var kv in lodged) {
					int over = player_.inv.add(kv.Key, kv.Value);
					if (over > 0) {
						player_.handOutput.items.TryGetValue(kv.Key, out int had);
						player_.handOutput.items[kv.Key] = had + over;
					}
					if (got.Length > 0) got += ", ";
					got += toStr(kv.Value) + " " + rules_.item(kv.Key).name + " back";
				}
				lodged_.Remove(id);
			}
			player_.needs.stamina = G.max(0.0f, player_.needs.stamina - 4.0f);
			life_.remove(id);
			r.message += got.Length == 0 ? "Nothing useful" : "+ " + got;
			string up = gainSkill(Skill.Survival, 6);
			if (up.Length > 0) r.message += ". " + up;
			return r;
		}

		// Feed the animal you aim at from your hand: to tame it, or to heal one of yours. Uses one of what you hold.
		public Result canFeed(uint id) {
			if (player_.dead || life_ == null) return Result.no("");
			life.Creature c = life_.find(id);
			if (c == null || !c.alive()) return Result.no("");
			life.SpeciesDef sd = life_.species().def(c.species);
			ItemStack hand = player_.inv.slots[player_.hotbar];
			if (hand.empty() || !sd.tameable()) return Result.no("");
			ItemDef food = rules_.item(hand.item);
			string who = c.tame ? c.name : "The " + SWL.lowerName(sd.name);
			if (!sd.eats(food.id)) return Result.no(who + " doesn't eat " + SWL.lowerName(food.name));
			DVec3 m = life_.center(c);
			if (G.hypot(m.x - player_.pos.x, m.z - player_.pos.z) > kFeedReach || G.abs(m.y - player_.pos.y) > 2.5)
				return Result.no(c.tame ? "Come closer to feed " + c.name : "Let it come closer to take the " + SWL.lowerName(food.name));
			if (c.tame && c.health >= c.maxHealth - 0.01f) return Result.no(c.name + " isn't hungry");
			return Result.yes(c.tame ? "Feed " + c.name : "Feed the " + SWL.lowerName(sd.name));
		}

		public Result feed(uint id) {
			Result r = canFeed(id);
			if (!r.ok) return r;
			ref ItemStack hand = ref player_.inv.slots[player_.hotbar];
			string foodId = rules_.item(hand.item).id, foodName = SWL.lowerName(rules_.item(hand.item).name);
			var o = new life.Observer();
			o.pos = player_.pos;
			o.present = true;
			life.FeedResult f = life_.feed(id, foodId, o, clock(), 1.0f - kHusbandryFeeds * skillFraction(Skill.Husbandry));
			life.Creature c = life_.find(id);
			string species = c != null ? SWL.lowerName(life_.species().def(c.species).name) : "animal";
			switch (f.what) {
				case Life.Feed.Fed:
					r = Result.yes("The " + species + " takes the " + foodName + " from your hand (" + toStr(f.fed) + " of " +
					               toStr(f.needed) + ")");
					break;
				case Life.Feed.Tamed: r = Result.yes("The " + species + " is tame! You call it " + c.name + "."); break;
				case Life.Feed.Healed: r = Result.yes(c.name + " eats the " + foodName + " and looks better"); break;
				case Life.Feed.Full: return Result.no(c.name + " isn't hungry");
				case Life.Feed.Scared: return Result.no("It's too frightened: come slowly, holding its food");
				case Life.Feed.Angry: return Result.no("It's too angry to eat from your hand");
				case Life.Feed.WrongFood: return Result.no("It doesn't eat " + foodName);
				default: return Result.no("It won't take food from you");
			}
			if (--hand.count <= 0) hand = new ItemStack();
			string up = gainSkill(Skill.Husbandry, f.what == Life.Feed.Tamed ? 15.0f : 3.0f);
			if (up.Length > 0) r.message += " " + up;
			return r;
		}

		// Your animals.
		public bool isPet(uint id) {
			life.Creature c = life_ != null ? life_.find(id) : null;
			return c != null && c.tame && c.alive();
		}

		public Result setPetStay(uint id, bool stay) {
			if (!isPet(id)) return Result.no("");
			life_.setStay(id, stay);
			life.Creature c = life_.find(id);
			return Result.yes(c.name + (stay ? " stays here" : " follows you"));
		}

		public Result renamePet(uint id, string name) {
			if (!isPet(id)) return Result.no("");
			life_.rename(id, name);
			return Result.yes();
		}

		public Result releasePet(uint id) {
			if (!isPet(id)) return Result.no("");
			string name = life_.find(id).name;
			life_.release(id);
			return Result.yes(name + " is free and wild again");
		}

		// The eggs a tame bird has laid, into your pack.
		public Result collectEggs(uint id) {
			if (!isPet(id)) return Result.no("");
			life.Creature c = life_.find(id);
			life.SpeciesDef sd = life_.species().def(c.species);
			if (sd.lays.Length == 0) return Result.no(c.name + " doesn't lay");
			if (c.eggs <= 0) return Result.no(c.name + " hasn't laid since you last looked");
			ItemIndex item = rules_.findItem(sd.lays);
			if (item == kNoItem) return Result.no("");
			int n = life_.takeEggs(id);
			int over = player_.inv.add(item, n);
			if (over > 0) {
				player_.handOutput.items.TryGetValue(item, out int had);
				player_.handOutput.items[item] = had + over;
			}
			return Result.yes("+ " + toStr(n) + " " + rules_.item(item).name + (n == 1 ? "" : "s") + " from " + c.name);
		}

		// Livestock: with a bucket in hand, milk one of your cows, goats or ewes (an adult female, once a milking
		// period); with shears in hand, shear one of your sheep or llamas (once its fleece is back). Husbandry gives
		// more of both (kHusbandryYield). Shearing wears the shears.
		public Result canMilk(uint id) {
			if (player_.dead || life_ == null) return Result.no("");
			life.Creature c = life_.find(id);
			if (c == null || !c.alive()) return Result.no("");
			ItemStack hand = player_.inv.slots[player_.hotbar];
			if (hand.empty() || rules_.item(hand.item).id != "pb:bucket") return Result.no("");
			life.SpeciesDef sd = life_.species().def(c.species);
			if (sd.milk.item.Length == 0) return Result.no("");
			if (!c.tame) return Result.no("Only one of your own animals lets you milk her");
			if (!c.female) return Result.no(c.name + " is a male: no milk there");
			if (c.young) return Result.no(c.name + " is too young to give milk");
			if (!SWL.nearPet(player_, life_, c)) return Result.no("Come closer to milk " + c.name);
			if (!Life.Ecosystem.canMilk(c, sd, clock())) {
				double next = c.milked + (double)sd.milk.days * daySeconds() - time_;
				int hours = G.max(1, (int)G.ceil(next / daySeconds() * 24.0));
				return Result.no(c.name + " has been milked: in " + toStr(hours) + (hours == 1 ? " hour" : " hours"));
			}
			return Result.yes("Milk " + c.name);
		}

		public Result milk(uint id) {
			Result r = canMilk(id);
			if (!r.ok) return r;
			life.Creature c = life_.find(id);
			life.SpeciesDef sd = life_.species().def(c.species);
			ItemIndex item = rules_.findItem(sd.milk.item);
			if (item == kNoItem) return Result.no("");
			int @base = life_.milk(id, clock());
			if (@base <= 0) return Result.no("");
			int n = @base + (int)G.floor((float)@base * kHusbandryYield * skillFraction(Skill.Husbandry) + 1e-4f);
			int over = player_.inv.add(item, n);
			if (over > 0) {
				player_.handOutput.items.TryGetValue(item, out int had);
				player_.handOutput.items[item] = had + over;
			}
			r = Result.yes("+ " + toStr(n) + " " + rules_.item(item).name + " from " + c.name);
			string up = gainSkill(Skill.Husbandry, 4.0f);
			if (up.Length > 0) r.message += " " + up;
			return r;
		}

		public Result canShear(uint id) {
			if (player_.dead || life_ == null) return Result.no("");
			life.Creature c = life_.find(id);
			if (c == null || !c.alive()) return Result.no("");
			ItemStack hand = player_.inv.slots[player_.hotbar];
			if (hand.empty()) return Result.no("");
			ItemDef tool = rules_.item(hand.item);
			if (!tool.isTool || tool.tool.kind != "shears") return Result.no("");
			life.SpeciesDef sd = life_.species().def(c.species);
			if (sd.wool.item.Length == 0) return Result.no("");
			if (!c.tame) return Result.no("Only one of your own animals stands still for the shears");
			if (c.young) return Result.no(c.name + " is too young to shear");
			if (!SWL.nearPet(player_, life_, c)) return Result.no("Come closer to shear " + c.name);
			if (c.shorn) {
				double next = c.shornAt + (double)sd.wool.days * daySeconds() - time_;
				int days = G.max(1, (int)G.ceil(next / daySeconds()));
				return Result.no(c.name + " was shorn: the fleece is back in " + toStr(days) + (days == 1 ? " day" : " days"));
			}
			return Result.yes("Shear " + c.name);
		}

		public Result shear(uint id) {
			Result r = canShear(id);
			if (!r.ok) return r;
			life.Creature c = life_.find(id);
			life.SpeciesDef sd = life_.species().def(c.species);
			ItemIndex item = rules_.findItem(sd.wool.item);
			if (item == kNoItem) return Result.no("");
			int @base = life_.shear(id, clock());
			if (@base <= 0) return Result.no("");
			int n = @base + (int)G.floor((float)@base * kHusbandryYield * skillFraction(Skill.Husbandry) + 1e-4f);
			player_.inv.wear(player_.hotbar, wearAmount());
			int over = player_.inv.add(item, n);
			if (over > 0) {
				player_.handOutput.items.TryGetValue(item, out int had);
				player_.handOutput.items[item] = had + over;
			}
			r = Result.yes("+ " + toStr(n) + " " + rules_.item(item).name + " from " + c.name);
			string up = gainSkill(Skill.Husbandry, 4.0f);
			if (up.Length > 0) r.message += " " + up;
			return r;
		}

		// Every one within 80 m comes to you.
		public Result callPets() {
			if (player_.dead || life_ == null) return Result.no("");
			if (life_.tameCount() == 0) return Result.no("You haven't tamed any animals yet");
			int n = life_.callTame(player_.pos, 80);
			if (n == 0) return Result.no("None of your animals is near enough to hear you");
			return Result.yes(n == 1 ? "You call your animal" : "You call your " + toStr(n) + " animals");
		}

		// Hits since the last call (animals on animals, animals on you, you on animals), for effects.
		public List<life.HitEvent> takeHits() {
			var @out = hits_;
			hits_ = new List<life.HitEvent>();
			return @out;
		}

		public List<life.Notice> takeNotices() {
			var @out = notices_;
			notices_ = new List<life.Notice>();
			return @out;
		}

		// ---- What you wear ----

		// Put on the armour or shield in a pack slot; what was worn there goes back where it came from.
		public Result putOn(int slot) {
			if (player_.dead) return Result.no("");
			if (slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ref ItemStack st = ref player_.inv.slots[slot];
			if (st.empty()) return Result.no("");
			ItemDef d = rules_.item(st.item);
			if (!d.wearable()) return Result.no("You can't wear that");
			ref ItemStack w = ref player_.worn[(int)d.wornSlot()];
			string name = SWL.lowerName(d.name);
			(w, st) = (st, w);  // what you wore goes where this came from
			if (d.isShield) return Result.yes("Your " + name + " is on your arm: hold Block to raise it");
			return Result.yes("You put on the " + name);
		}

		// Back into the pack.
		public Result takeOff(WornSlot s) {
			ref ItemStack w = ref player_.worn[(int)s];
			if (w.empty()) return Result.no("");
			if (player_.inv.room(w.item) < 1) return Result.no("Your pack is full");
			string name = SWL.lowerName(rules_.item(w.item).name);
			player_.inv.add(w.item, 1, w.durability);
			w = new ItemStack();
			if (s == WornSlot.Shield) player_.blocking = false;
			return Result.yes("You took off the " + name);
		}

		// Share of a blow your armour takes away, all of it together.
		public float protection(life.DamageType t) {
			// Pieces stack the way layers do: each takes its share of what got through the one before.
			float through = 1;
			foreach (ItemStack w in player_.worn)
				if (!w.empty() && rules_.item(w.item).isArmor) through *= 1.0f - rules_.item(w.item).armor.against(t);
			return G.min(kMaxProtection, 1.0f - through);
		}

		// Weight worn: armour and shield.
		public float load() {
			float kg = 0;
			foreach (ItemStack w in player_.worn) {
				if (w.empty()) continue;
				ItemDef d = rules_.item(w.item);
				kg += d.isArmor ? d.armor.weight : d.isShield ? d.shield.weight : 0.0f;
			}
			return kg;
		}

		// Degrees C your armour adds.
		public float wornWarmth() {
			float c = 0;
			foreach (ItemStack w in player_.worn)
				if (!w.empty() && rules_.item(w.item).isArmor) c += rules_.item(w.item).armor.warmth;
			return c;
		}

		// Heavy armour, or a raised shield, slows you.
		public float speedScale() {
			// Up to a tenth slower in the heaviest plate; half speed behind a raised shield.
			float s = 1.0f - G.min(0.1f, load() * 0.006f);
			if (player_.blocking) s *= 0.5f;
			return s;
		}

		// Raise (or lower) the shield, facing where you look. A raised shield stops a share of blows from in front, for
		// stamina, and shoves the attacker back; you can't strike or draw behind it.
		public Result canBlock() {
			if (player_.dead) return Result.no("");
			if (worn(WornSlot.Shield).empty()) return Result.no("No shield: make one and put it on");
			if (player_.needs.stamina < 1) return Result.no("Too tired to hold your shield up");
			return Result.yes("");
		}

		public void setBlocking(bool on, DVec3 facing) {
			if (on && !canBlock().ok) on = false;
			if (on && !player_.blocking) {  // raising it lets go of a draw
				player_.draw = -1;
			}
			player_.blocking = on;
			double l = G.sqrt(facing.x * facing.x + facing.z * facing.z);
			if (l > 1e-6) player_.facing = new DVec3(facing.x / l, 0, facing.z / l);
		}

		// A blow on the player: the shield, then armour, take their share.
		void guard(ref life.HitEvent h) {
			float before = h.damage;
			if (before <= 0) return;
			// A raised shield, facing the blow.
			ref ItemStack sh = ref player_.worn[(int)WornSlot.Shield];
			if (player_.blocking && !sh.empty()) {
				ShieldInfo si = rules_.item(sh.item).shield;
				double l = G.sqrt(h.dir.x * h.dir.x + h.dir.z * h.dir.z);
				// h.dir runs from the attacker to you: the attacker is the other way.
				double cosA = l > 1e-6 ? -(h.dir.x * player_.facing.x + h.dir.z * player_.facing.z) / l : 1.0;
				if (cosA >= G.cos((double)si.arc * 3.14159265358979 / 180.0)) {
					float stopped = h.damage * si.block;
					float cost = stopped * si.stamina;
					if (cost > player_.needs.stamina && cost > 0) {  // too tired to take all of it
						stopped *= player_.needs.stamina / cost;
						cost = player_.needs.stamina;
					}
					player_.needs.stamina -= cost;
					h.damage -= stopped;
					h.blocked = stopped > 0;
					if (h.blocked && life_ != null) life_.stagger(h.attacker, 0.25f + 0.6f * si.block * stopped / before);
					sh.durability -= stopped;
					if (sh.durability <= 0) {
						notices_.Add(new life.Notice(0, "Your " + SWL.lowerName(rules_.item(sh.item).name) + " broke!", true));
						sh = new ItemStack();
						player_.blocking = false;
					}
				}
			}
			// Armour takes its share of what's left; each piece wears with what it stops.
			float p = protection(h.type);
			float absorbed = h.damage * p;
			if (absorbed > 0) {
				float weights = 0;
				foreach (ItemStack w in player_.worn)
					if (!w.empty() && rules_.item(w.item).isArmor) weights += rules_.item(w.item).armor.against(h.type);
				for (int i = 0; i < player_.worn.Length; ++i) {
					ref ItemStack w = ref player_.worn[i];
					if (w.empty() || !rules_.item(w.item).isArmor || weights <= 0) continue;
					w.durability -= absorbed * rules_.item(w.item).armor.against(h.type) / weights;
					if (w.durability <= 0) {
						notices_.Add(new life.Notice(0, "Your " + SWL.lowerName(rules_.item(w.item).name) + " fell apart!", true));
						w = new ItemStack();
					}
				}
				h.damage -= absorbed;
				h.armour = absorbed;
			}
			// Venom gets in only as far as the sting does.
			if (h.venom > 0) h.venom *= h.damage / before;
		}
	}
}

file static class SWL {
	public const double kPi = 3.14159265358979323846;
	public const float kStartTimeOfDay = 0.30f;  // a new world starts at 7 in the morning
	public const double kCellM = world.kCellM;
	public const long kDeepestDig = -2000;

	public static world.CellPos cellAt(DVec3 m) =>
		new world.CellPos((long)G.floor(m.x / kCellM), (long)G.floor(m.y / kPlateM), (long)G.floor(m.z / kCellM));

	public static DVec3 cellCenterM(world.CellPos c) => new DVec3((c.x + 0.5) * kCellM, (c.y + 0.5) * kPlateM, (c.z + 0.5) * kCellM);

	public static double dist(DVec3 a, DVec3 b) {
		double dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
		return G.sqrt(dx * dx + dy * dy + dz * dz);
	}

	public static bool overlaps(TickBox a, TickBox b) =>
		a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y && a.min.z < b.max.z &&
		b.min.z < a.max.z;

	public static TickBox cellTicks(world.CellPos c) =>
		new TickBox(new IVec3(c.x * kTicksPerStud, c.y * kTicksPerPlate, c.z * kTicksPerStud),
		            new IVec3((c.x + 1) * kTicksPerStud, (c.y + 1) * kTicksPerPlate, (c.z + 1) * kTicksPerStud));

	// Slab test of a ray against a box; t is in the ray's units.
	public static bool rayBox(DVec3 o, DVec3 d, DVec3 lo, DVec3 hi, ref double tHit) {
		int axis = 0;
		return rayBox(o, d, lo, hi, ref tHit, ref axis);
	}

	public static bool rayBox(DVec3 o, DVec3 d, DVec3 lo, DVec3 hi, ref double tHit, ref int axis) {
		double t0 = 0, t1 = 1e300;
		int ax = -1;
		double[] O = { o.x, o.y, o.z }, D = { d.x, d.y, d.z }, L = { lo.x, lo.y, lo.z }, H = { hi.x, hi.y, hi.z };
		for (int k = 0; k < 3; ++k) {
			if (G.abs(D[k]) < 1e-12) {
				if (O[k] < L[k] || O[k] > H[k]) return false;
				continue;
			}
			double a = (L[k] - O[k]) / D[k], b = (H[k] - O[k]) / D[k];
			if (a > b) (a, b) = (b, a);
			if (a > t0) {
				t0 = a;
				ax = k;
			}
			t1 = G.min(t1, b);
			if (t0 > t1) return false;
		}
		tHit = t0;
		axis = ax;
		return true;
	}

	public static string fmtSeconds(float s) => sprintf("%.1f s", s);

	// std::tolower byte by byte: ASCII letters only.
	public static string lowerName(string s) {
		var c = s.ToCharArray();
		for (int i = 0; i < c.Length; ++i)
			if (c[i] >= 'A' && c[i] <= 'Z') c[i] = (char)(c[i] + 32);
		return new string(c);
	}

	// The pet you aim at, close enough to handle; the message names it.
	public static bool nearPet(survival.Player p, life.Ecosystem eco, life.Creature c) {
		DVec3 m = eco.center(c);
		return G.hypot(m.x - p.pos.x, m.z - p.pos.z) <= survival.SurvivalWorld.kFeedReach && G.abs(m.y - p.pos.y) <= 2.5;
	}
}
