// src/life/Ecosystem.cpp (and the Ecosystem class of Ecosystem.hpp): the animals of a world. See Ecosystem.Types.cs.
namespace PolyBrick;

public static partial class life {
	public sealed class Ecosystem {
		public Ecosystem(SpeciesLibrary lib) { lib_ = lib; }

		public SpeciesLibrary species() => lib_;
		public void setSeed(ulong seed) { seed_ = seed; }

		// Forgets every animal and every kill (a new world).
		public void clear() {
			creatures_.Clear();
			byId_.Clear();
			active_.Clear();
			prowled_.Clear();
			kills_.Clear();
			hits_.Clear();
			notices_.Clear();
			thefts_.Clear();
			nextId_ = 1;
			nextGroup_ = 1;
		}

		// Regions within this radius of the player fill with animals; ones beyond `despawnRadius` are put away.
		public float spawnRadius = 112, despawnRadius = 176;
		public bool autoSpawn = true;          // tests turn it off and place animals themselves
		public int maxCreatures = 140;
		public float carcassSeconds = 600;     // a carcass lasts this long (real seconds) unless butchered first
		public float healthScale = 1;          // wild animals spawn with this much more health (difficulty)
		public float enemySpawnScale = 1;      // regions hold this many times the enemies (difficulty)
		public float nightEnemies = 1;         // after dark, night enemies (spiders, scorpions) come up this many times over again
		public float tameLeash = 48;           // metres: a following animal further than this catches up at once
		// A safe area (round the world's spawn): enemies don't spawn in it, don't step into it, and leave you be while
		// you're inside. 0: none.
		public DVec3 safeCentre = new DVec3();
		public float safeRadius = 0;
		public bool inSafe(DVec3 p) => safeRadius > 0 && EcoL.hdist(p, safeCentre) < safeRadius;

		public IReadOnlyList<Creature> creatures() => creatures_;

		public Creature find(uint id) => byId_.TryGetValue(id, out int i) ? creatures_[i] : null;
		public Creature findMut(uint id) => byId_.TryGetValue(id, out int i) ? creatures_[i] : null;

		float rand(Creature c) {
			c.rng = noise.mix64(c.rng);
			return (float)noise.unit(c.rng);
		}

		public static ulong regionKey(long rx, long rz) => ((ulong)(uint)(int)rx << 32) | (uint)(int)rz;
		public static ulong regionAt(double x, double z) => regionKey((long)Math.Floor(x / kRegionM), (long)Math.Floor(z / kRegionM));
		static long regionX(ulong region) => (int)(uint)(region >> 32);
		static long regionZ(ulong region) => (int)(uint)region;

		// Puts an animal down (tests, and spawning). Returns its id.
		public uint spawn(ushort s, DVec3 pos, uint group = 0, bool leader = false, bool young = false, ulong home = 0) {
			SpeciesDef d = lib_.def(s);
			var c = new Creature();
			c.id = nextId_++;
			c.species = s;
			c.pos = pos;
			c.group = group;
			c.leader = leader;
			c.young = young;
			c.home = home != 0 ? home : regionAt(pos.x, pos.z);
			c.rng = noise.mix64(seed_ ^ noise.mix64((ulong)c.id * 0x9E37UL + s));
			c.adultScale = d.scaleMin + (d.scaleMax - d.scaleMin) * rand(c);
			c.grow = young ? rand(c) * 0.6f : 1.0f;  // a young one met in the wild is some way along
			c.scale = c.adultScale * (young ? 0.6f + 0.4f * c.grow : 1.0f);
			c.maxHealth = c.health = d.health * (young ? 0.5f + 0.5f * c.grow : 1.0f) * G.max(0.1f, healthScale);
			c.female = leader ? d.has(kMatriarch) : rand(c) < 0.5f;
			c.yaw = (float)(rand(c) * 2 * EcoL.kPi);
			c.hunger = rand(c) * 0.5f;
			c.think = rand(c) * 0.5f;
			c.warned = 1000;
			c.avoid = rand(c) < 0.5f ? 1 : -1;
			c.goal = pos;
			c.mode = d.has(kAmbush) ? Mode.Ambush : Mode.Idle;
			byId_[c.id] = creatures_.Count;
			creatures_.Add(c);
			return c.id;
		}
		public uint newGroup() => nextGroup_++;

		public void remove(uint id) {
			if (!byId_.TryGetValue(id, out int i)) return;
			byId_.Remove(id);
			if (i + 1 != creatures_.Count) {
				creatures_[i] = creatures_[creatures_.Count - 1];
				byId_[creatures_[i].id] = i;
			}
			creatures_.RemoveAt(creatures_.Count - 1);
		}

		// The point at the middle of an animal's body.
		public DVec3 center(Creature c) {
			SpeciesDef d = lib_.def(c.species);
			double h = (c.alive() ? d.height : d.width) * c.scale * 0.5;
			return new DVec3(c.pos.x, c.pos.y + h, c.pos.z);
		}

		bool active(SpeciesDef d, Clock clock) {
			if (d.has(kHibernate) && clock.winter()) return false;  // asleep till spring
			// By the sun, so winter nights (long) bring the night animals out sooner and keep them out later.
			bool day = clock.daylight();
			switch (d.schedule) {
				case Schedule.Day: return day;
				case Schedule.Night: return !day;
				case Schedule.Twilight: return !(clock.sun() > 0.68f * clock.noon());  // all but the middle of the day
				default: return true;
			}
		}

		Creature leaderOf(Creature c) {
			if (c.group == 0 || c.leader) return null;
			foreach (Creature o in creatures_)
				if (o.group == c.group && o.leader && o.alive()) return o;
			return null;
		}

		int groupSize(uint group) {
			if (group == 0) return 1;
			int n = 0;
			foreach (Creature o in creatures_)
				if (o.group == group && o.alive()) ++n;
			return n;
		}

		int groupIndex(Creature c) {
			if (c.group == 0) return 0;
			int n = 0;
			foreach (Creature o in creatures_) {
				if (o.id == c.id) return n;
				if (o.group == c.group && o.alive()) ++n;
			}
			return n;
		}

		void setMode(Creature c, Mode m) {
			if (c.mode == m) return;
			c.mode = m;
			c.modeTime = 0;
			c.windup = -1;
		}

		void notice(Creature c, string text, bool always = false) {
			if (G.empty(text) || (c.warned < 20 && !always)) return;
			if (!always) c.warned = 0;
			notices_.Add(new Notice(c.id, text, always));
		}

		void leaveGroup(Creature c) {
			if (c.leader && c.group != 0)
				foreach (Creature o in creatures_)
					if (o.id != c.id && o.group == c.group && o.alive() && !o.young) {
						o.leader = true;
						break;
					}
			c.group = 0;
			c.leader = false;
		}

		// ---- Regions -------------------------------------------------------------------------------------------------

		// Kills in a region that haven't been replaced yet.
		public int depletion(ulong region, ushort s, double now, double daySeconds) {
			if (!kills_.TryGetValue(region, out List<Kill> list)) return 0;
			double regrow = (double)lib_.def(s).regrowDays * daySeconds;
			int n = 0;
			foreach (Kill k in list)
				if (k.species == s && now < k.time + regrow) ++n;
			return n;
		}

		public void recordKill(ulong region, ushort s, double time) {
			if (!kills_.TryGetValue(region, out List<Kill> list)) kills_[region] = list = new List<Kill>();
			list.Add(new Kill(s, time));
		}
		public bool regionActive(ulong region) => active_.ContainsKey(region);

		void spawnRegions(Habitat h, Observer player, Clock clock) {
			// Forget kills that have been replaced.
			foreach (ulong region in new List<ulong>(kills_.Keys)) {
				List<Kill> v = kills_[region];
				v.RemoveAll(k => k.species >= lib_.size() ||
				                 clock.time >= k.time + (double)lib_.def(k.species).regrowDays * clock.daySeconds);
				if (v.Count == 0) kills_.Remove(region);
			}
			if (!player.present) return;
			long prx = (long)Math.Floor(player.pos.x / kRegionM);
			long prz = (long)Math.Floor(player.pos.z / kRegionM);
			// Distance from the player to the nearest point of a region.
			double dist(long rx, long rz) {
				double x0 = rx * kRegionM, z0 = rz * kRegionM;
				double dx = G.max(x0 - player.pos.x, 0.0, player.pos.x - (x0 + kRegionM));
				double dz = G.max(z0 - player.pos.z, 0.0, player.pos.z - (z0 + kRegionM));
				return G.hypot(dx, dz);
			}
			// Put away far regions and their animals.
			active_.eraseWhere((key, n) => {
				if (dist(regionX(key), regionZ(key)) > despawnRadius) {
					for (int i = creatures_.Count; i-- > 0;)
						if (creatures_[i].home == key && !creatures_[i].tame) remove(creatures_[i].id);
					prowled_.Remove(key);
					return true;
				}
				return false;
			});
			// Fill near ones, nearest first.
			int R = (int)Math.Ceiling(spawnRadius / kRegionM) + 1;
			var todo = new List<(double d, ulong key)>();
			for (long dx = -R; dx <= R; ++dx)
				for (long dz = -R; dz <= R; ++dz) {
					long rx = prx + dx, rz = prz + dz;
					ulong key = regionKey(rx, rz);
					if (active_.ContainsKey(key)) continue;
					double d = dist(rx, rz);
					if (d <= spawnRadius) todo.Add((d, key));
				}
			G.sort(todo, (a, b) => a.d < b.d || (!(b.d < a.d) && a.key < b.key));
			foreach (var (d, key) in todo) activate(key, h, player, clock);
			// After dark, the regions already about you get their night's prowlers too.
			if (!clock.daylight())
				foreach (ulong key in active_.keys()) prowl(key, h, player, clock);
		}

		double regionDensity(ulong region, ushort s, Habitat h) {
			// The region's biomes, from five spots (water counts as no habitat), looked up once for every species.
			if (!spots_.TryGetValue(region, out sbyte[] spots)) {
				if (spots_.Count > 4096) spots_.Clear();
				long rx = regionX(region), rz = regionZ(region);
				double x0 = rx * kRegionM, z0 = rz * kRegionM;
				double[] sx = { 0.5, 0.25, 0.75, 0.25, 0.75 }, sz = { 0.5, 0.25, 0.25, 0.75, 0.75 };
				var b = new sbyte[5];
				for (int i = 0; i < 5; ++i) {
					double x = x0 + sx[i] * kRegionM, z = z0 + sz[i] * kRegionM;
					b[i] = h.water(x, z) ? (sbyte)-1 : (sbyte)h.biome(x, z);
				}
				spots_[region] = spots = b;
			}
			SpeciesDef d = lib_.def(s);
			double dens = 0;
			foreach (sbyte b in spots)
				if (b >= 0) dens += d.density[b];
			return dens / 5;
		}

		void activate(ulong region, Habitat h, Observer player, Clock clock) {
			active_[region] = 1;
			long rx = regionX(region), rz = regionZ(region);
			// Each visit puts the animals in different places; how many there are depends only on the region and the kills.
			ulong visit = (ulong)(clock.time / 60.0);
			double areaKm2 = kRegionM * kRegionM / 1e6;
			for (ushort s = 0; s < lib_.size(); ++s) {
				SpeciesDef d = lib_.def(s);
				if (d.has(kMigrate) && clock.winter()) continue;  // flown south
				double dens = regionDensity(region, s, h);
				if (dens <= 0) continue;
				double avgGroup = (d.groupMin + d.groupMax) * 0.5;
				double groupsF = dens * areaKm2 / avgGroup * (d.enemy() ? G.max(0.0f, enemySpawnScale) : 1.0f);
				int groups = (int)Math.Floor(groupsF);
				if (noise.unit(noise.hash(seed_, EcoL.kSpawnSalt + s, rx, rz)) < groupsF - groups) ++groups;
				if (groups == 0) continue;
				var sizes = new List<int>();
				for (int g = 0; g < groups; ++g) {
					double u = noise.unit(noise.hash(seed_, EcoL.kSpawnSalt + 1000 + (ulong)s * 31 + (ulong)g, rx, rz));
					sizes.Add(d.groupMin + G.min(d.groupMax - d.groupMin, (int)(u * (d.groupMax - d.groupMin + 1))));
				}
				// Take out the animals killed here that haven't been replaced, from the last groups first.
				int gone = depletion(region, s, clock.time, clock.daySeconds);
				for (int g = groups - 1; g >= 0 && gone > 0; --g) {
					int take = G.min(gone, sizes[g]);
					sizes[g] -= take;
					gone -= take;
				}
				for (int g = 0; g < groups; ++g) placeGroup(region, s, g, sizes[g], h, player, clock, visit, false);
			}
			if (!clock.daylight()) prowl(region, h, player, clock);
		}

		void prowl(ulong region, Habitat h, Observer player, Clock clock) {
			long night = clock.night();
			if (prowled_.TryGetValue(region, out long last) && last == night) return;
			prowled_[region] = night;
			if (nightEnemies <= 0) return;
			// More of the night's enemies come up after dark: extra groups on top of the region's own, for this night only.
			long rx = regionX(region), rz = regionZ(region);
			ulong visit = noise.mix64(0x6e164700UL + (ulong)night);
			double areaKm2 = kRegionM * kRegionM / 1e6;
			for (ushort s = 0; s < lib_.size(); ++s) {
				SpeciesDef d = lib_.def(s);
				if (!d.enemy() || d.schedule != Schedule.Night) continue;
				double dens = regionDensity(region, s, h);
				if (dens <= 0) continue;
				double avgGroup = (d.groupMin + d.groupMax) * 0.5;
				double groupsF = dens * areaKm2 / avgGroup * G.max(0.0f, enemySpawnScale) * nightEnemies;
				int groups = (int)Math.Floor(groupsF);
				if (noise.unit(noise.hash(seed_ ^ visit, EcoL.kSpawnSalt + 5000 + s, rx, rz)) < groupsF - groups) ++groups;
				for (int g = 0; g < groups; ++g) {
					double u = noise.unit(noise.hash(seed_ ^ visit, EcoL.kSpawnSalt + 6000 + (ulong)s * 31 + (ulong)g, rx, rz));
					int n = d.groupMin + G.min(d.groupMax - d.groupMin, (int)(u * (d.groupMax - d.groupMin + 1)));
					placeGroup(region, s, g, n, h, player, clock, visit, true);
				}
			}
		}

		bool placeGroup(ulong region, ushort s, int g, int n, Habitat h, Observer player, Clock clock, ulong visit, bool prowler) {
			if (n <= 0 || creatures_.Count >= maxCreatures) return false;
			SpeciesDef d = lib_.def(s);
			long rx = regionX(region), rz = regionZ(region);
			double x0 = rx * kRegionM, z0 = rz * kRegionM;
			// A spot in the region where this species lives, away from the player.
			DVec3 at = new DVec3();
			bool found = false;
			for (int t = 0; t < 12 && !found; ++t) {
				ulong hh = noise.hash(seed_ ^ noise.mix64(visit), EcoL.kSpawnSalt + 2000 + (ulong)s * 131 + (ulong)g * 17 + (ulong)t, rx, rz);
				double x = x0 + 2 + noise.unit(hh) * (kRegionM - 4), z = z0 + 2 + noise.unit(noise.mix64(hh)) * (kRegionM - 4);
				bool wet = h.water(x, z);
				if ((wet && !d.has(kSwim)) || d.density[(int)h.biome(x, z)] <= 0) continue;
				double y = wet ? h.waterY(x, z) : h.groundY(x, z);
				if (player.present && EcoL.hdist(new DVec3(x, y, z), player.pos) < 28) continue;
				if (d.enemy() && inSafe(new DVec3(x, y, z))) continue;
				double half = d.width * 0.5;
				if (!wet && h.blocked(new DVec3(x - half, y + d.stepHeight, z - half), new DVec3(x + half, y + d.height, z + half))) continue;
				at = new DVec3(x, y, z);
				found = true;
			}
			if (!found) return false;
			bool social = n > 1 || d.has(kHerd) || d.has(kPack);
			uint group = social ? newGroup() : 0;
			for (int i = 0; i < n && creatures_.Count < maxCreatures; ++i) {
				DVec3 p = at;
				if (i > 0) {
					ulong hh = noise.hash(seed_, EcoL.kSpawnSalt + 3000 + (ulong)i, (long)(at.x * 10), (long)(at.z * 10));
					double a = noise.unit(hh) * 2 * EcoL.kPi, r = 1.5 + noise.unit(noise.mix64(hh)) * (2.0 + n * 0.4);
					var q = new DVec3(at.x + Math.Sin(a) * r, 0, at.z + Math.Cos(a) * r);
					if (!h.water(q.x, q.z)) p = new DVec3(q.x, h.groundY(q.x, q.z), q.z);
					else if (d.has(kSwim)) p = new DVec3(q.x, h.waterY(q.x, q.z), q.z);
				}
				bool young = !prowler && i > 0 && d.youngChance > 0 &&
				             noise.unit(noise.hash(seed_, EcoL.kSpawnSalt + 4000 + (ulong)i, rx + g, rz)) < d.youngChance;
				uint id = spawn(s, p, group, i == 0 && group != 0, young, region);
				Creature c = findMut(id);
				c.prowler = prowler;
				c.swimming = d.has(kSwim) && h.water(p.x, p.z);
				if (d.has(kBurrow) && !active(d, clock)) c.mode = Mode.Burrowed;
			}
			return true;
		}

		// ---- Senses and decisions ------------------------------------------------------------------------------------

		void alarmGroup(Creature c, DVec3 threat, uint threatId, bool fight) {
			if (c.group == 0) return;
			foreach (Creature o in creatures_) {
				if (o.id == c.id || o.group != c.group || !o.alive() || EcoL.hdist(o.pos, c.pos) > 35) continue;
				if (fight && !o.young) {
					o.target = threatId;
					o.angerAt = threatId;
					o.anger = G.max(o.anger, 12.0f);
					setMode(o, Mode.Chase);
				} else if (o.mode != Mode.Flee) {
					o.target = threatId;
					o.goal = threat;
					o.anger = G.max(o.anger, 6.0f);
					o.angerAt = threatId;
					setMode(o, Mode.Flee);
				}
				o.think = 0.3f;
			}
		}

		void think(Creature c, Habitat h, Observer player, Clock clock) {
			SpeciesDef d = lib_.def(c.species);
			c.lured = false;
			if (c.tame) {
				if (c.mode == Mode.Dead || c.windup >= 0) return;
				thinkTame(c, h, player, clock);
				return;
			}
			bool on = active(d, clock);
			double pd = player.present ? EcoL.hdist(c.pos, player.pos) : 1e9;
			c.think = (pd > 80 ? 1.0f : 0.25f) + rand(c) * 0.1f;
			// On the wing, away from something or on its way somewhere: nothing to decide until it lands (but a gull breaks
			// off a flight for food in your hand).
			bool foodInSight = d.has(kSteal) && player.present && player.heldFood && c.cooldown <= 0 && pd < d.sight;
			if (c.flying && (c.mode == Mode.Flee || (c.mode == Mode.Fly && !foodInSight))) return;

			// Senses: sleeping animals only hear, and day animals see less at night.
			bool asleep = c.mode == Mode.Sleep || c.mode == Mode.Burrowed;
			bool sentinel = d.has(kSentinel) && (c.leader || groupIndex(c) == 1);
			float sight = d.sight * (sentinel ? 1.5f : 1.0f) * (d.schedule == Schedule.Day && !on ? 0.6f : 1.0f);
			if (asleep) sight = 0;
			float hearing = d.hearing * (player.sprinting ? 2.0f : player.sneaking ? 0.5f : 1.0f) * (asleep ? 0.5f : 1.0f);
			if (asleep && d.has(kHibernate) && clock.winter()) hearing *= 0.3f;  // deep in its winter sleep
			bool playerSafe = d.enemy() && player.present && inSafe(player.pos);
			bool sensesPlayer =
				player.present && !playerSafe && Math.Abs(player.pos.y - c.pos.y) < 12 && pd < G.max(sight, hearing);
			// Dawn: the rooster crows, once a morning. A displaying tom or peacock calls when you come near.
			if (d.has(kCrow) && c.leader && c.alive() && clock.daylight() && clock.sun() < 0.25f) {
				long morning = clock.night();
				if (c.crowed != morning) {
					c.crowed = morning;
					c.warned = 1000;
					notice(c, d.warning);
				}
			}
			if (d.has(kFan) && c.leader && sensesPlayer && pd < 14 && c.warned > 45 && on && EcoL.calm(c.mode)) notice(c, d.warning);
			// The safe area: an enemy in it walks out, and one after you gives up when you're in it.
			if (d.enemy() && c.alive() && safeRadius > 0) {
				bool inside = inSafe(c.pos);
				if (inside || (playerSafe && (c.target == kPlayer || c.angerAt == kPlayer))) {
					if (c.target == kPlayer) c.target = 0;
					if (c.angerAt == kPlayer) c.anger = 0;
					c.windup = -1;
					if (inside) {
						double ox = c.pos.x - safeCentre.x, oz = c.pos.z - safeCentre.z;
						double ol = G.hypot(ox, oz);
						if (ol < 0.01) { ox = 1; oz = 0; }
						else { ox /= ol; oz /= ol; }
						c.goal = new DVec3(safeCentre.x + ox * (safeRadius + 12), c.pos.y, safeCentre.z + oz * (safeRadius + 12));
						setMode(c, Mode.Wander);
						c.hold = 6;
					} else if (!EcoL.calm(c.mode)) {
						setMode(c, Mode.Idle);
						c.hold = 2;
					}
					return;
				}
			}
			if (c.target == kPlayer && !player.present) {
				c.target = 0;
				c.anger = 0;
				if (!EcoL.calm(c.mode)) setMode(c, Mode.Idle);
			}
			bool targetPos(uint id, ref DVec3 @out) {
				if (id == kPlayer) {
					if (!player.present) return false;
					@out = player.pos;
					return true;
				}
				Creature o = find(id);
				if (o == null || !o.alive()) return false;
				@out = o.pos;
				return true;
			}
			void attackOrChase(uint who, bool charge) {
				c.target = who;
				if (charge && d.has(kCharge)) setMode(c, Mode.Charge);
				else if (c.mode != Mode.Attack && c.mode != Mode.Charge) setMode(c, Mode.Chase);
			}

			// Burrowers rest under the sand and burst out when something steps close.
			if (c.mode == Mode.Burrowed) {
				if (sensesPlayer && pd < 3.0) {
					c.target = kPlayer;
					c.anger = 10;
					c.angerAt = kPlayer;
					setMode(c, Mode.Attack);
					notice(c, d.warning);
					return;
				}
				if (!on) return;
				setMode(c, Mode.Idle);
			}

			// Busy: an attack in progress, warning, eating, or the alert pause before bolting play out in act().
			if (c.mode == Mode.Dead) return;
			if (c.mode == Mode.Warn && c.modeTime < 2.2f) return;
			if (c.mode == Mode.Alert && c.modeTime < 1.0f) return;
			if (c.windup >= 0) return;

			// Whoever hurt it: get away, or get even.
			if (c.anger > 0) {
				DVec3 tp = new DVec3();
				if (targetPos(c.angerAt, ref tp)) {
					double td = EcoL.hdist(c.pos, tp);
					bool fights = d.temperament != Temperament.Skittish && d.temperament != Temperament.Wary && d.attack.damage > 0;
					if (fights || (d.has(kKick) && td < d.length * c.scale * 0.5 + 1.2 && c.cooldown <= 0)) {
						if (c.young) {
							c.target = c.angerAt;
							c.goal = tp;
							setMode(c, Mode.Flee);
							return;
						}
						if (c.mode == Mode.Retreat) return;
						attackOrChase(c.angerAt, d.has(kCharge) && c.mode != Mode.Charge && td > 3);
						return;
					}
					c.target = c.angerAt;
					c.goal = tp;
					setMode(c, Mode.Flee);
					return;
				}
				c.anger = 0;
			}

			// Predators of this species nearby.
			Creature threat = null;
			double threatD = 1e9;
			if (d.fears.Count != 0 && !asleep) {
				foreach (Creature o in creatures_) {
					if (!o.alive() || o.mode == Mode.Burrowed) continue;
					if (!d.fears.Contains(o.species)) continue;
					double od = EcoL.hdist(o.pos, c.pos);
					// A stalking hunter is hard to notice; one that's resting is ignored unless it's close.
					double range = o.mode == Mode.Stalk ? sight * 0.35 : EcoL.hunting(o.mode) ? sight : sight * 0.45;
					if (od < range && od < threatD) {
						threat = o;
						threatD = od;
					}
				}
			}
			if (threat != null) {
				if (d.has(kFreeze) && threatD > 7 && threat.target != c.id && c.mode != Mode.Flee) {
					c.target = threat.id;
					setMode(c, Mode.Freeze);
					return;
				}
				c.target = threat.id;
				c.goal = threat.pos;
				if (c.mode != Mode.Flee) alarmGroup(c, threat.pos, threat.id, false);
				setMode(c, Mode.Flee);
				return;
			}

			// Food in the player's hand: it comes to take it.
			if (sensesPlayer && !asleep && c.anger <= 0 && lured(c, player)) {
				c.lured = true;
				c.target = kPlayer;
				c.hold = 0;
				setMode(c, Mode.Follow);
				return;
			}
			// ... or, a seagull, to snatch it.
			if (d.has(kSteal) && c.alive() && !asleep && c.anger <= 0 && on) {
				if (c.mode == Mode.Chase && c.target == kPlayer) {
					if (player.heldFood && sensesPlayer && c.cooldown <= 0 && c.modeTime < 25) return;  // keep after it
					c.target = 0;
					setMode(c, Mode.Idle);  // act() brings it down
					c.hold = 2;
					return;
				}
				if (player.heldFood && sensesPlayer && c.cooldown <= 0 && pd < sight && pd > 2.5) {
					c.target = kPlayer;
					c.goal = player.pos;
					setMode(c, Mode.Chase);
					return;
				}
			}

			// The player, by temperament.
			if (sensesPlayer) {
				switch (d.temperament) {
					case Temperament.Skittish: {
						double flee = player.sprinting ? G.max(sight, hearing) : G.max((double)sight * 0.6, (double)hearing);
						if (pd < flee) {
							if (d.has(kFreeze) && pd > 7 && !player.sprinting && c.mode != Mode.Flee) {
								c.target = kPlayer;
								setMode(c, Mode.Freeze);
								return;
							}
							if (sentinel && c.mode != Mode.Alert && c.mode != Mode.Flee && pd > 8) {
								c.target = kPlayer;
								setMode(c, Mode.Alert);
								return;
							}
							c.target = kPlayer;
							c.goal = player.pos;
							if (c.mode != Mode.Flee) alarmGroup(c, player.pos, kPlayer, false);
							setMode(c, Mode.Flee);
							return;
						}
						break;
					}
					case Temperament.Wary: {
						if (pd < G.max(10.0f, sight * 0.5f) || (player.sprinting && pd < sight)) {
							c.target = kPlayer;
							c.goal = player.pos;
							setMode(c, Mode.Flee);
							return;
						}
						if (d.has(kCurious) && on && pd < sight * 1.4 && (c.mode == Mode.Follow ? c.target == kPlayer : rand(c) < 0.15f)) {
							c.target = kPlayer;
							setMode(c, Mode.Follow);
							return;
						}
						break;
					}
					case Temperament.Defensive: {
						// Too close to it, or to the group's young.
						bool young = false;
						if (d.has(kGuardYoung))
							foreach (Creature o in creatures_)
								if (o.group == c.group && c.group != 0 && o.young && o.alive() && EcoL.hdist(o.pos, player.pos) < d.personalSpace)
									young = true;
						if ((pd < d.personalSpace || young) && !c.young) {
							if (c.warned > 8 && (d.has(kTrumpet) || d.has(kCharge)) && c.mode != Mode.Warn) {
								c.target = kPlayer;
								setMode(c, Mode.Warn);
								notice(c, d.warning);
								return;
							}
							if (pd < d.personalSpace * 0.6 || young || c.mode == Mode.Warn) {
								c.anger = 8;
								c.angerAt = kPlayer;
								if (d.has(kHerd)) alarmGroup(c, player.pos, kPlayer, true);
								attackOrChase(kPlayer, true);
								return;
							}
						}
						if (c.young && pd < d.personalSpace) {
							c.target = kPlayer;
							c.goal = player.pos;
							setMode(c, Mode.Flee);
							return;
						}
						break;
					}
					case Temperament.Territorial: {
						if (pd < d.sight * 0.6f) {
							if (c.mode != Mode.Warn && c.warned > 12 && pd > d.personalSpace) {
								c.target = kPlayer;
								setMode(c, Mode.Warn);
								notice(c, d.warning);
								return;
							}
							if (pd < d.personalSpace || (c.mode == Mode.Warn && c.modeTime > 4)) {
								c.anger = 10;
								c.angerAt = kPlayer;
								attackOrChase(kPlayer, true);
								return;
							}
							c.target = kPlayer;
							setMode(c, Mode.Warn);
							return;
						}
						break;
					}
					case Temperament.Predator: {
						int pack = d.has(kPack) ? groupSize(c.group) : 1;
						bool bold = c.hunger > 0.7f && on && (!d.has(kPack) || pack >= 3) && pd < sight * 0.7;
						if (bold || pd < d.personalSpace) {
							if (!EcoL.hunting(c.mode)) notice(c, d.warning);
							c.anger = 10;
							c.angerAt = kPlayer;
							if (d.has(kPack)) alarmGroup(c, player.pos, kPlayer, true);
							c.target = kPlayer;
							setMode(c, d.has(kStalk) && pd > 12 && c.mode != Mode.Chase ? Mode.Stalk : Mode.Chase);
							return;
						}
						if (d.has(kRoar) && c.leader && pd < sight && c.warned > 30 && EcoL.calm(c.mode)) {
							c.target = kPlayer;
							setMode(c, Mode.Warn);
							notice(c, d.warning);
							return;
						}
						if (pd < 9 && !on) {  // disturbed while resting: get up and move off
							c.target = kPlayer;
							setMode(c, Mode.Retreat);
							return;
						}
						break;
					}
					case Temperament.Hostile: {
						double engage = on ? sight : sight * 0.4;
						if (d.has(kAmbush) && c.mode == Mode.Ambush && pd > 7 && !on) break;  // by day it waits for you to come closer
						if (pd < engage) {
							if (c.mode != Mode.Chase && c.mode != Mode.Attack) notice(c, d.warning);
							c.target = kPlayer;
							if (c.mode != Mode.Attack) setMode(c, Mode.Chase);
							return;
						}
						break;
					}
				}
			}

			// Hunting other animals.
			if (d.prey.Count != 0) {
				if (EcoL.hunting(c.mode) && c.target != kPlayer) {
					DVec3 tp = new DVec3();
					if (targetPos(c.target, ref tp) && EcoL.hdist(tp, c.pos) < sight * 1.5 && c.modeTime < 25) return;  // keep at it
					c.target = 0;
					setMode(c, Mode.Idle);
				}
				if (on && c.hunger > 0.5f && EcoL.calm(c.mode)) {
					uint prey = 0;
					// The pack leader picks the prey; the rest join in.
					Creature pl = leaderOf(c);
					if (pl != null && d.has(kPack)) {
						if (EcoL.hunting(pl.mode) && pl.target != kPlayer) prey = pl.target;
					} else {
						double best = sight;
						foreach (Creature o in creatures_) {
							if (!o.alive() || o.mode == Mode.Burrowed) continue;
							if (!d.prey.Contains(o.species)) continue;
							double od = EcoL.hdist(o.pos, c.pos) * (o.young ? 0.7 : 1.0);
							if (od < best) {
								best = od;
								prey = o.id;
							}
						}
					}
					if (prey != 0) {
						DVec3 tp = new DVec3();
						targetPos(prey, ref tp);
						c.target = prey;
						setMode(c, d.has(kStalk) && EcoL.hdist(tp, c.pos) > 12 ? Mode.Stalk : Mode.Chase);
						return;
					}
				}
			} else if (EcoL.hunting(c.mode) && c.anger <= 0) {
				// Hostile or territorial animals that lost the player.
				DVec3 tp = new DVec3();
				double give = G.max(sight, hearing) * 1.6;
				if (!targetPos(c.target, ref tp) || EcoL.hdist(tp, c.pos) > give) {
					c.target = 0;
					setMode(c, d.has(kAmbush) ? Mode.Ambush : Mode.Idle);
				}
				return;
			}

			// Fleeing until safe.
			if (c.mode == Mode.Flee || c.mode == Mode.Freeze) {
				DVec3 tp = new DVec3();
				bool known = targetPos(c.target, ref tp);
				if (known) c.goal = tp;
				if (known && EcoL.hdist(tp, c.pos) < G.max(sight, hearing) * 1.1 && c.modeTime < 14) return;
				c.target = 0;
				setMode(c, Mode.Idle);
				c.hold = 0;
			}
			if (c.mode == Mode.Eat && c.modeTime < 35) return;
			if (c.mode == Mode.Retreat && c.modeTime < 3.5f) return;
			if (c.mode == Mode.Warn) {
				c.target = 0;
				setMode(c, Mode.Idle);
			}
			if (c.mode == Mode.Follow && c.target == kPlayer && (!sensesPlayer || !on)) {
				c.target = 0;
				setMode(c, Mode.Idle);
			}
			if (!EcoL.calm(c.mode) && c.mode != Mode.Ambush) setMode(c, Mode.Idle);

			// Birds: the flock takes to the air after its leader; roosting at night, and down again in the morning.
			if (d.flies()) {
				Creature bl = leaderOf(c);
				if (bl != null && bl.flying && !c.flying) {
					c.dest = bl.dest;
					c.perchDest = false;
					takeOff(c);
					setMode(c, Mode.Fly);
					c.hold = 40;
					return;
				}
				if (c.perched) {
					if (!on) {
						setMode(c, Mode.Perch);
						c.hold = 30;
						return;
					}
					if (c.hold > 0 && c.mode == Mode.Perch) return;
					DVec3 at = new DVec3();
					if (landSpot(c, h, c.pos, 12, ref at)) {  // down for the day
						c.dest = at;
						c.perchDest = false;
						takeOff(c);
						setMode(c, Mode.Fly);
						c.hold = 30;
						return;
					}
					setMode(c, Mode.Perch);
					c.hold = 10;
					return;
				}
				if (!on && d.has(kPerch) && !c.flying && (bl == null || bl.perched || bl.flying)) {
					DVec3 at = new DVec3();
					if (h.findPerch(c.pos, 30, ref at)) {  // up to roost
						c.dest = at;
						c.perchDest = true;
						takeOff(c);
						setMode(c, Mode.Fly);
						c.hold = 30;
						return;
					}
				}
			}

			// Calm: what it does with its day.
			if (c.hold > 0 && c.mode != Mode.Idle) {
				// Stay with the group.
				Creature gl = leaderOf(c);
				if (gl != null && !c.flying && EcoL.hdist(gl.pos, c.pos) > 6 + groupSize(c.group) &&
				    c.mode != Mode.Sleep && c.mode != Mode.Rest && c.mode != Mode.Perch) {
					setMode(c, Mode.Follow);
					c.target = gl.id;
				}
				return;
			}
			if (d.has(kAmbush)) {
				setMode(c, Mode.Ambush);
				c.hold = 10;
				return;
			}
			Creature l = leaderOf(c);
			if (!on) {
				if (d.has(kBurrow) && !player.present) {
					setMode(c, Mode.Burrowed);
					return;
				}
				if (d.has(kBurrow) && pd > 6) {
					setMode(c, Mode.Burrowed);
					return;
				}
				if (l != null && EcoL.hdist(l.pos, c.pos) > 4) {
					c.target = l.id;
					setMode(c, Mode.Follow);
					c.hold = 3;
					return;
				}
				setMode(c, d.schedule == Schedule.Twilight ? Mode.Rest : Mode.Sleep);
				c.hold = 20 + rand(c) * 20;
				return;
			}
			if (l != null && EcoL.hdist(l.pos, c.pos) > 5 + groupSize(c.group)) {
				c.target = l.id;
				setMode(c, Mode.Follow);
				c.hold = 4;
				return;
			}
			long hx = regionX(c.home), hz = regionZ(c.home);
			var home = new DVec3((hx + 0.5) * kRegionM, 0, (hz + 0.5) * kRegionM);
			float roll = rand(c);
			void wander() {
				bool farFromHome = EcoL.hdist(c.pos, home) > 70;
				// Waterfowl keep to the water when there is some about: most of their goals are on it, a few ashore.
				bool wantWater = d.has(kSwim) && rand(c) < 0.7f;
				for (int t = 0; t < (d.has(kSwim) ? 6 : 1); ++t) {
					double a = farFromHome ? Math.Atan2(home.x - c.pos.x, home.z - c.pos.z) + (rand(c) - 0.5) : rand(c) * 2 * EcoL.kPi;
					double r = (l != null ? 3.0 : 8.0) + rand(c) * (l != null ? 5.0 : 16.0);
					DVec3 from = l != null ? l.pos : c.pos;
					c.goal = new DVec3(from.x + Math.Sin(a) * r, 0, from.z + Math.Cos(a) * r);
					if (!d.has(kSwim) || h.water(c.goal.x, c.goal.z) == wantWater) break;
				}
				setMode(c, Mode.Wander);
				c.hold = 15;
			}
			// A bird now and then flies somewhere instead of walking (the leader decides for its flock; gulls wheel about most).
			if (d.flies() && !c.flying && (c.leader || l == null) && roll < (d.has(kSteal) ? 0.45f : d.has(kPerch) ? 0.3f : 0.15f)) {
				double a = rand(c) * 2 * EcoL.kPi, r = 15 + rand(c) * 30;
				DVec3 at = new DVec3();
				if (landSpot(c, h, new DVec3(c.pos.x + Math.Sin(a) * r, 0, c.pos.z + Math.Cos(a) * r), 8, ref at)) {
					c.dest = at;
					c.perchDest = false;
					takeOff(c);
					setMode(c, Mode.Fly);
					c.hold = 40;
					return;
				}
			}
			switch (d.diet) {
				case Diet.Grazer:
					if (roll < 0.6f) {
						setMode(c, Mode.Graze);
						c.hold = 4 + rand(c) * 8;
					} else if (roll < 0.88f) {
						wander();
					} else {
						setMode(c, Mode.Idle);
						c.hold = 2 + rand(c) * 3;
					}
					break;
				case Diet.Browser: {
					DVec3 tree = new DVec3();
					if (roll < 0.6f && d.has(kBrowseTall) && h.findFood(Habitat.Food.TallTree, c.pos, 30, ref tree)) {
						c.goal = tree;
						setMode(c, Mode.Browse);
						c.hold = 10 + rand(c) * 10;
					} else if (roll < 0.75f) {
						setMode(c, Mode.Graze);
						c.hold = 4 + rand(c) * 4;
					} else {
						wander();
					}
					break;
				}
				case Diet.Omnivore: {
					DVec3 bush = new DVec3();
					if (roll < 0.45f && d.has(kForageBushes) && h.findFood(Habitat.Food.Bush, c.pos, 30, ref bush)) {
						c.goal = bush;
						setMode(c, Mode.Forage);
						c.hold = 10 + rand(c) * 8;
					} else if (roll < 0.6f && d.has(kRoot)) {
						c.goal = c.pos;
						setMode(c, Mode.Forage);
						c.hold = 4 + rand(c) * 6;
					} else if (roll < 0.9f) {
						wander();
					} else {
						setMode(c, Mode.Idle);
						c.hold = 3;
					}
					break;
				}
				case Diet.Carnivore:
					if (roll < 0.55f) {
						wander();
					} else if (roll < 0.8f || c.hunger < 0.3f) {
						setMode(c, Mode.Rest);
						c.hold = 8 + rand(c) * 10;
					} else {
						setMode(c, Mode.Idle);
						c.hold = 3;
					}
					break;
			}
		}

		// ---- Tame animals --------------------------------------------------------------------------------------------

		// Would this animal come for the food in the player's hand?
		public bool lured(Creature c, Observer p) {
			SpeciesDef d = lib_.def(c.species);
			if (c.tame || !c.alive() || !d.tameable() || !p.present || G.empty(p.held) || p.sprinting) return false;
			if (!d.eats(p.held)) return false;
			return !d.enemy() || p.sneaking;  // an enemy only trusts someone who comes slowly, crouched
		}

		void thinkTame(Creature c, Habitat h, Observer player, Clock clock) {
			SpeciesDef d = lib_.def(c.species);
			c.think = 0.25f + rand(c) * 0.1f;
			c.hunger = 0;
			// An egg a day, by daylight.
			if (!G.empty(d.lays) && clock.daylight() && !c.young && c.female) {
				if (c.laid < 0) c.laid = clock.time - clock.daySeconds * 0.5;
				else if (clock.time - c.laid >= clock.daySeconds) {
					c.laid = clock.time;
					if (c.eggs < 12) ++c.eggs;
					notice(c, c.name + " laid an egg.", true);
				}
			}
			// A goose honks when an enemy comes near you.
			if (d.has(kHonk) && player.present && c.warned > 15)
				foreach (Creature o in creatures_) {
					if (!o.alive() || o.tame || !lib_.def(o.species).enemy() || EcoL.hdist(o.pos, player.pos) > 25) continue;
					if (!(EcoL.hunting(o.mode) || o.target == kPlayer || o.mode == Mode.Warn)) continue;
					notice(c, c.name + " honks!");
					break;
				}
			Creature foe(uint id) {
				if (id == 0 || id == kPlayer) return null;
				Creature o = find(id);
				return o != null && o.alive() && !o.tame ? o : null;
			}
			// A tame animal never holds a grudge against you.
			if (c.angerAt == kPlayer) c.anger = 0;
			if (c.mode == Mode.Eat && c.modeTime < 6) return;  // a quick bite of what it caught
			// Something hurt it: fighters fight back, the rest run.
			if (c.anger > 0) {
				Creature o = foe(c.angerAt);
				if (o != null) {
					c.target = o.id;
					if (d.fighter()) {
						if (!EcoL.hunting(c.mode)) setMode(c, Mode.Chase);
					} else {
						c.goal = o.pos;
						setMode(c, Mode.Flee);
					}
					return;
				}
				c.anger = 0;
			}
			// Already fighting for you: keep at it while the foe lives and is near.
			if (EcoL.hunting(c.mode)) {
				Creature o = foe(c.target);
				if (o != null && EcoL.hdist(o.pos, c.pos) < 30 && c.modeTime < 30) return;
				c.target = 0;
				setMode(c, Mode.Idle);
			}
			// Fighters go for whatever is coming for you.
			if (d.fighter() && player.present && !c.stay) {
				Creature best = null;
				double bestD = 20;
				foreach (Creature o in creatures_) {
					if (!o.alive() || o.tame || o.target != kPlayer || !(EcoL.hunting(o.mode) || o.mode == Mode.Warn)) continue;
					double od = EcoL.hdist(o.pos, player.pos);
					if (od < bestD) {
						bestD = od;
						best = o;
					}
				}
				if (best != null) {
					c.target = best.id;
					setMode(c, Mode.Chase);
					return;
				}
			}
			// The timid ones still run from wild animals that eat them.
			if (!d.fighter() && d.fears.Count != 0) {
				Creature threat = null;
				double threatD = 1e9;
				foreach (Creature o in creatures_) {
					if (!o.alive() || o.tame || o.mode == Mode.Burrowed) continue;
					if (!d.fears.Contains(o.species)) continue;
					double od = EcoL.hdist(o.pos, c.pos);
					if (od < (EcoL.hunting(o.mode) ? d.sight * 0.8 : d.sight * 0.35) && od < threatD) {
						threat = o;
						threatD = od;
					}
				}
				if (threat != null) {
					c.target = threat.id;
					c.goal = threat.pos;
					setMode(c, Mode.Flee);
					return;
				}
			}
			if (c.mode == Mode.Flee || c.mode == Mode.Retreat || c.mode == Mode.Eat) setMode(c, Mode.Idle);

			// Something calm to do for a while, where it is.
			void pastime(float scale) {
				float roll = rand(c);
				if ((d.diet == Diet.Grazer || d.diet == Diet.Browser) && roll < 0.5f) setMode(c, Mode.Graze);
				else if (roll < 0.8f) setMode(c, Mode.Idle);
				else setMode(c, Mode.Rest);
				c.hold = (3 + rand(c) * 6) * scale;
			}
			if (c.stay || !player.present) {
				if (!c.stay) c.stayAt = c.pos;
				if (EcoL.hdist(c.pos, c.stayAt) > 4) {
					c.goal = c.stayAt;
					c.target = 0;
					setMode(c, Mode.Wander);
					c.hold = 10;
					return;
				}
				if (c.mode == Mode.Wander || c.mode == Mode.Follow) setMode(c, Mode.Idle);
				if (c.hold > 0) return;
				pastime(2);
				return;
			}
			double pd = EcoL.hdist(c.pos, player.pos);
			if (pd > tameLeash || Math.Abs(player.pos.y - c.pos.y) > 16) {
				// Lost you: it turns up beside you, on dry ground you can see.
				for (int t = 0; t < 12; ++t) {
					double a = rand(c) * 2 * EcoL.kPi, r = 2.5 + rand(c) * 2;
					double x = player.pos.x + Math.Sin(a) * r, z = player.pos.z + Math.Cos(a) * r;
					if (h.water(x, z)) continue;
					double y = h.groundY(x, z);
					if (Math.Abs(y - player.pos.y) > 2.5) continue;
					double half = d.width * c.scale * 0.5;
					if (h.blocked(new DVec3(x - half, y + d.stepHeight, z - half), new DVec3(x + half, y + G.max(0.3, (double)d.height * c.scale), z + half)))
						continue;
					c.pos = new DVec3(x, y, z);
					c.speed = 0;
					c.yaw = EcoL.yawTo(c.pos, player.pos);
					setMode(c, Mode.Idle);
					c.hold = 1;
					return;
				}
			}
			if (pd > 4.5) {
				c.target = kPlayer;
				setMode(c, Mode.Follow);
				return;
			}
			if (c.mode == Mode.Follow || c.mode == Mode.Wander) {
				setMode(c, Mode.Idle);
				c.hold = 1 + rand(c) * 2;
			}
			if (c.hold > 0) return;
			pastime(1);
		}

		// The player feeds an animal `item` from their hand (the caller takes the item away if it ate).
		// tameScale: fewer feeds to tame (a skilled hand), 0..1 of the species' usual count.
		public FeedResult feed(uint id, string item, Observer player, Clock clock, float tameScale = 1) {
			var r = new FeedResult();
			Creature c = findMut(id);
			if (c == null || !c.alive() || c.mode == Mode.Burrowed) return r;
			SpeciesDef d = lib_.def(c.species);
			r.fed = c.fed;
			r.needed = c.feedsNeeded;
			if (!d.tameable()) {
				r.what = Feed.CantTame;
				return r;
			}
			if (!d.eats(item)) {
				r.what = Feed.WrongFood;
				return r;
			}
			if (c.tame) {
				if (c.health >= c.maxHealth - 0.01f) {
					r.what = Feed.Full;
					return r;
				}
				c.health = G.min(c.maxHealth, c.health + c.maxHealth * 0.3f);
				r.what = Feed.Healed;
				return r;
			}
			if (c.anger > 0 && c.angerAt == kPlayer) {
				r.what = Feed.Angry;
				return r;
			}
			if (c.mode == Mode.Flee && c.target == kPlayer) {
				r.what = Feed.Scared;
				return r;
			}
			if (c.feedsNeeded <= 0) {
				int rolled = G.clamp(d.tameMin + (int)(rand(c) * (float)(d.tameMax - d.tameMin + 1)), d.tameMin, d.tameMax);
				c.feedsNeeded = G.max(1, (int)G.lround((float)rolled * G.clamp(tameScale, 0.1f, 1.0f)));
			}
			++c.fed;
			r.fed = c.fed;
			r.needed = c.feedsNeeded;
			// It stops to eat, facing you.
			c.target = kPlayer;
			c.yaw = EcoL.yawTo(c.pos, player.pos);
			c.speed = 0;
			setMode(c, Mode.Idle);
			c.hold = 2;
			c.think = 1.5f;
			if (c.fed < c.feedsNeeded) {
				r.what = Feed.Fed;
				return r;
			}
			makeTame(id, clock.time);
			r.what = Feed.Tamed;
			return r;
		}

		// Makes it the player's at once (feed() calls this on the last feed; tests and scripted runs call it directly).
		public void makeTame(uint id, double time) {
			Creature c = findMut(id);
			if (c == null || !c.alive() || c.tame) return;
			// Yours now. Its home region gets another in its place, in time.
			if (!c.prowler) recordKill(c.home, c.species, time);
			c.prowler = false;
			leaveGroup(c);
			c.tame = true;
			c.stay = false;
			c.lured = false;
			c.anger = 0;
			c.hunger = 0;
			c.name = EcoL.kPetNames[(ulong)(rand(c) * (float)EcoL.kPetNames.Length) % (ulong)EcoL.kPetNames.Length];
			c.target = kPlayer;
			setMode(c, Mode.Follow);
		}

		public void setStay(uint id, bool stay) {
			Creature c = findMut(id);
			if (c == null || !c.tame) return;
			c.stay = stay;
			c.stayAt = c.pos;
			c.hold = 0;
			c.think = 0;
			if (stay) setMode(c, Mode.Idle);
		}

		public void rename(uint id, string name) {
			Creature c = findMut(id);
			if (c == null || !c.tame) return;
			string n = G.substr(name, 0, 24);
			n = n.TrimEnd(' ').TrimStart(' ');
			if (!G.empty(n)) c.name = n;
		}

		public void release(uint id) {   // wild again
			Creature c = findMut(id);
			if (c == null || !c.tame) return;
			c.tame = c.stay = false;
			c.fed = c.feedsNeeded = 0;
			c.name = "";
			c.home = regionAt(c.pos.x, c.pos.z);
			c.target = 0;
			c.hold = 0;
			c.think = 0;
			setMode(c, Mode.Idle);
		}

		// Tame animals in range stop staying and come; returns how many.
		public int callTame(DVec3 to, double radius) {
			int n = 0;
			foreach (Creature c in creatures_) {
				if (!c.tame || !c.alive() || EcoL.hdist(c.pos, to) > radius) continue;
				c.stay = false;
				c.target = kPlayer;
				c.hold = 0;
				if (!EcoL.hunting(c.mode)) setMode(c, Mode.Follow);
				++n;
			}
			return n;
		}

		public int tameCount() {
			int n = 0;
			foreach (Creature c in creatures_) n += c.tame && c.alive() ? 1 : 0;
			return n;
		}

		// ---- Movement ------------------------------------------------------------------------------------------------

		bool canStand(Creature c, DVec3 at, double fromY, Habitat h) {
			double y = 0;
			return canStand(c, at, fromY, h, ref y);
		}
		bool canStand(Creature c, DVec3 at, double fromY, Habitat h, ref double yOut) {
			SpeciesDef d = lib_.def(c.species);
			if (h.water(at.x, at.z)) {
				if (!d.has(kSwim)) return false;
				double wy = h.waterY(at.x, at.z);  // afloat
				if (Math.Abs(wy - fromY) > 3.0) return false;
				yOut = wy;
				return true;
			}
			// Enemies stay out of the safe area (one already in it may only step outwards).
			if (d.enemy() && !c.tame && inSafe(at) && EcoL.hdist(at, safeCentre) < EcoL.hdist(c.pos, safeCentre)) return false;
			double y = h.groundY(at.x, at.z);
			if (y - fromY > d.stepHeight + 0.01) return false;  // too steep to step up
			if (fromY - y > 3.0) return false;                    // a cliff
			double half = d.width * c.scale * 0.5;
			if (h.blocked(new DVec3(at.x - half, y + d.stepHeight, at.z - half), new DVec3(at.x + half, y + G.max(0.3, (double)d.height * c.scale), at.z + half)))
				return false;
			yOut = y;
			return true;
		}

		void steer(Creature c, float dt, Habitat h, DVec3 goal, float speed, bool away = false) {
			SpeciesDef d = lib_.def(c.species);
			double vx = goal.x - c.pos.x, vz = goal.z - c.pos.z;
			if (away) {
				vx = -vx;
				vz = -vz;
			}
			if (G.hypot(vx, vz) < 0.05 || speed <= 0) {
				c.speed = G.max(0.0f, c.speed - 8 * dt);
				return;
			}
			float want = (float)Math.Atan2(vx, vz);
			if (c.mode == Mode.Flee && d.has(kZigzag)) {
				c.zig += dt * 4.5f;
				want += MathF.Sin(c.zig) * 0.8f;
			}
			// Probe ahead; turn round whatever is in the way.
			double look = G.clamp((double)c.speed * 0.5, 0.5, 2.0) + d.length * c.scale * 0.5;
			float pick = 99;
			foreach (float o in EcoL.kOffsets) {
				float a = want + o * (float)c.avoid;
				if (canStand(c, EcoL.ahead(c.pos, a, look), c.pos.y, h) && canStand(c, EcoL.ahead(c.pos, a, look * 0.5), c.pos.y, h)) {
					pick = o * (float)c.avoid;
					break;
				}
			}
			if (pick > 50) {
				c.speed = 0;
				c.avoid = -c.avoid;
				c.yaw = EcoL.wrap(c.yaw + (float)c.avoid * d.turn * dt);
				return;
			}
			if (Math.Abs(pick) > 0.01f && c.modeTime > 0.5f && rand(c) < 0.02f) c.avoid = -c.avoid;
			float turn = d.turn * (c.mode == Mode.Charge ? 0.45f : 1.0f);
			float diff = EcoL.wrap(want + pick - c.yaw);
			c.yaw = EcoL.wrap(c.yaw + G.clamp(diff, -turn * dt, turn * dt));
			// Slow down for sharp turns.
			float target = speed * (Math.Abs(diff) > 1.2f ? 0.4f : 1.0f);
			float accel = 6.0f + d.run;
			c.speed += G.clamp(target - c.speed, -accel * dt, accel * dt);
			DVec3 np = EcoL.ahead(c.pos, c.yaw, (double)c.speed * dt);
			double y = 0;
			if (canStand(c, np, c.pos.y, h, ref y)) {
				c.pos.x = np.x;
				c.pos.z = np.z;
				c.pos.y += (y - c.pos.y) * G.min(1.0, (double)dt * 14.0);
				if (Math.Abs(y - c.pos.y) < 0.01) c.pos.y = y;
				if (d.has(kSwim)) c.swimming = h.water(c.pos.x, c.pos.z);
			} else {
				c.speed = 0;
				c.avoid = -c.avoid;
			}
		}

		// ---- Birds ---------------------------------------------------------------------------------------------------
		// A flight goes to c.dest (a perch when c.perchDest); steerAir flies towards `aim` (`level`: at aim's height,
		// else cruising, then coming down over it); flyTo flies to dest and lands there.

		bool landSpot(Creature c, Habitat h, DVec3 near, double radius, ref DVec3 at) {
			SpeciesDef d = lib_.def(c.species);
			for (int t = 0; t < 10; ++t) {
				double a = rand(c) * 2 * EcoL.kPi, r = t == 0 ? 0 : rand(c) * radius;
				double x = near.x + Math.Sin(a) * r, z = near.z + Math.Cos(a) * r;
				if (h.water(x, z)) {
					if (!d.has(kSwim)) continue;
					at = new DVec3(x, h.waterY(x, z), z);
					return true;
				}
				double y = h.groundY(x, z);
				double half = d.width * c.scale * 0.5;
				if (h.blocked(new DVec3(x - half, y + 0.05, z - half), new DVec3(x + half, y + G.max(0.3, (double)d.height * c.scale), z + half))) continue;
				at = new DVec3(x, y, z);
				return true;
			}
			return false;
		}

		void takeOff(Creature c) {
			c.flying = true;
			c.perched = false;
			c.swimming = false;
			c.vy = 2.5f;
			c.speed = G.max(c.speed, lib_.def(c.species).walk);
			c.windup = -1;
		}

		// Up and away from `threat`: to a spot well off, a tree if it perches.
		void fleeFlight(Creature c, Habitat h, DVec3 threat) {
			SpeciesDef d = lib_.def(c.species);
			double ax = c.pos.x - threat.x, az = c.pos.z - threat.z;
			double a = G.hypot(ax, az) < 0.01 ? rand(c) * 2 * EcoL.kPi : Math.Atan2(ax, az);
			a += (rand(c) - 0.5) * 1.2;
			double r = 25 + rand(c) * 20;
			var to = new DVec3(c.pos.x + Math.Sin(a) * r, 0, c.pos.z + Math.Cos(a) * r);
			DVec3 at = new DVec3();
			c.perchDest = false;
			if (d.has(kPerch) && rand(c) < 0.7f && h.findPerch(to, 16, ref at)) {
				c.dest = at;
				c.perchDest = true;
			} else if (landSpot(c, h, to, 10, ref at)) {
				c.dest = at;
			} else {
				c.dest = new DVec3(to.x, h.groundY(to.x, to.z), to.z);
			}
			takeOff(c);
		}

		void steerAir(Creature c, float dt, Habitat h, DVec3 aim, float speed, bool level) {
			SpeciesDef d = lib_.def(c.species);
			double hd = EcoL.hdist(c.pos, aim);
			// Banks round towards it (a bird can't spin on the spot in the air; slow, it turns tighter).
			float turn = d.turn * G.clamp(1.0f - c.speed / (2 * G.max(speed, 1.0f)), 0.5f, 1.0f);
			if (hd > 0.5) {
				float diff = EcoL.wrap(EcoL.yawTo(c.pos, aim) - c.yaw);
				c.yaw = EcoL.wrap(c.yaw + G.clamp(diff, -turn * dt, turn * dt));
			}
			// Height: at the aim's own height (its flock, its prey), or cruising on the way and coming down over the spot.
			double ground = h.groundY(c.pos.x, c.pos.z);
			double wantY = level ? aim.y : hd > 10 ? G.max(ground + d.cruise, aim.y + 2.0) : aim.y + (hd / 10) * d.cruise;
			wantY = G.max(wantY, ground + G.min(level ? 0.9 : 1.2, hd * 0.3));  // clear of the ground, until it's there
			float climb = speed * 0.6f;
			float vyWant = (float)G.clamp((wantY - c.pos.y) * 1.5, -(double)climb, (double)climb);
			c.vy += G.clamp(vyWant - c.vy, -8 * dt, 8 * dt);
			// Slows for the landing, or to come in on what it's after.
			float target = level ? (hd > 3 ? speed : G.max(1.5f, speed * (float)(hd / 3)))
			                     : hd > 6 ? speed : hd < 2 ? d.walk * 0.6f : G.max(d.walk, speed * (float)(hd / 6));
			float accel = 4.0f + speed * 0.5f;
			c.speed += G.clamp(target - c.speed, -accel * dt, accel * dt);
			DVec3 np = EcoL.ahead(c.pos, c.yaw, (double)c.speed * dt);
			np.y = c.pos.y + (double)c.vy * dt;
			// A trunk or a wall ahead: up and over.
			double half = d.width * c.scale * 0.5;
			if (h.blocked(new DVec3(np.x - half, np.y, np.z - half), new DVec3(np.x + half, np.y + (double)d.height * c.scale, np.z + half))) {
				c.vy = climb;
				c.pos.y += (double)climb * dt;
				return;
			}
			c.pos = np;
			c.glide += ((c.vy < -0.2f && hd > 3 ? 1.0f : 0.0f) - c.glide) * G.min(1.0f, dt * 2);
		}

		void flyTo(Creature c, float dt, Habitat h, float speed) {
			steerAir(c, dt, h, c.dest, speed, false);
			if (EcoL.hdist(c.pos, c.dest) > 1.0 || Math.Abs(c.pos.y - c.dest.y) > 0.4) return;
			if (!c.perchDest) {
				// Still clear? Else a spot beside it, or further on.
				DVec3 at = new DVec3();
				if (!landSpot(c, h, c.dest, 4, ref at)) {
					double a = rand(c) * 2 * EcoL.kPi;
					c.dest = new DVec3(c.dest.x + Math.Sin(a) * 8, 0, c.dest.z + Math.Cos(a) * 8);
					c.dest.y = h.groundY(c.dest.x, c.dest.z);
					return;
				}
				if (EcoL.hdist(at, c.dest) > 0.5) {
					c.dest = at;
					return;
				}
			}
			land(c, h);
		}

		void land(Creature c, Habitat h) {
			SpeciesDef d = lib_.def(c.species);
			c.flying = false;
			c.vy = 0;
			c.glide = 0;
			c.speed = 0;
			c.pos = c.dest;
			if (c.perchDest) {
				c.perched = true;
				c.perchDest = false;
				setMode(c, Mode.Perch);
				c.hold = 20 + rand(c) * 40;
				return;
			}
			c.swimming = d.has(kSwim) && h.water(c.pos.x, c.pos.z);
			setMode(c, Mode.Idle);
			c.hold = 1 + rand(c) * 3;
			c.think = G.min(c.think, 0.3f);
		}

		// Someone took eggs from a nest at `at`: the birds that guard nests within `radius` come for the player.
		public void disturb(DVec3 at, double radius) {
			bool first = true;
			foreach (Creature c in creatures_) {
				SpeciesDef d = lib_.def(c.species);
				if (!c.alive() || c.tame || c.young || !d.has(kGuardNest) || EcoL.hdist(c.pos, at) > radius) continue;
				c.anger = 14;
				c.angerAt = kPlayer;
				c.target = kPlayer;
				c.think = 0;
				if (first) {
					c.warned = 1000;
					notice(c, d.warning);
					first = false;
				}
			}
		}

		// Tame birds lay an egg a day; this takes the eggs one has laid (0 if none, or not a tame bird).
		public int takeEggs(uint id) {
			Creature c = findMut(id);
			if (c == null || !c.tame) return 0;
			int n = c.eggs;
			c.eggs = 0;
			return n;
		}

		// ---- Livestock ----
		// A tame adult female of a milking species gives milk once per `milk.days`: how many of `milk.item`
		// (0 if she can't be milked now, or it isn't a tame adult female with milk). Marks her milked at `clock.time`.
		public int milk(uint id, Clock clock) {
			Creature c = findMut(id);
			if (c == null || !c.alive()) return 0;
			SpeciesDef d = lib_.def(c.species);
			if (!canMilk(c, d, clock)) return 0;
			c.milked = clock.time;
			return d.milk.count;
		}

		// A tame animal of a wool species gives its fleece once per `wool.days`: how many of `wool.item` (0 if shorn
		// already, or not a tame wool animal). Marks it shorn at `clock.time`.
		public int shear(uint id, Clock clock) {
			Creature c = findMut(id);
			if (c == null || !c.alive()) return 0;
			SpeciesDef d = lib_.def(c.species);
			if (!canShear(c, d)) return 0;
			c.shornAt = clock.time;
			c.shorn = true;
			return d.wool.count;
		}
		// Whether a tame wool animal has its fleece back (false while shorn).
		public static bool canShear(Creature c, SpeciesDef d) => !G.empty(d.wool.item) && c.tame && !c.shorn && !c.young;
		public static bool canMilk(Creature c, SpeciesDef d, Clock clock) =>
			!G.empty(d.milk.item) && c.tame && c.female && !c.young &&
			(c.milked < 0 || clock.time - c.milked >= (double)d.milk.days * clock.daySeconds);

		// Seagulls that snatched the food from the player's hand since the last call (the caller takes the item away).
		public List<uint> takeThefts() {
			List<uint> @out = thefts_;
			thefts_ = new List<uint>();
			return @out;
		}

		// ---- Fighting ------------------------------------------------------------------------------------------------

		void damage(Creature v, float amount, DamageType type, DVec3 point, DVec3 dir, uint attacker, Clock clock) {
			if (!v.alive()) return;
			SpeciesDef d = lib_.def(v.species);
			var e = new HitEvent();
			e.point = point;
			e.dir = dir;
			e.damage = amount;
			e.type = type;
			e.attacker = attacker;
			e.victim = v.id;
			e.victimSpecies = v.species;
			v.health -= amount;
			v.hurt = 0.35f;
			if (v.health <= 0) {
				v.health = 0;
				e.killed = true;
				setMode(v, Mode.Dead);
				v.deadTime = 0;
				v.speed = 0;
				v.windup = -1;
				if (v.perched) {  // falls out of the tree
					v.perched = false;
					v.flying = true;
					v.vy = 0;
				}
				if (v.tame) notice(v, (G.empty(v.name) ? "Your " + d.name : v.name) + " died.", true);
				else if (!v.prowler) recordKill(v.home, v.species, clock.time);  // a night's prowler isn't one of the region's own
				// The group gets a new leader.
				if (v.leader && v.group != 0) {
					v.leader = false;
					foreach (Creature o in creatures_)
						if (o.group == v.group && o.alive() && !o.young) {
							o.leader = true;
							break;
						}
				}
				if (attacker != kPlayer) {
					Creature a = findMut(attacker);
					if (a != null) {
						a.target = v.id;
						a.goal = v.pos;
						a.anger = 0;
						setMode(a, Mode.Eat);
					}
				}
			} else {
				v.anger = 12;
				v.angerAt = attacker;
				v.think = 0;
				// Knocked back a little.
				v.pos.x += dir.x * 0.25;
				v.pos.z += dir.z * 0.25;
				bool fights = d.temperament != Temperament.Skittish && d.temperament != Temperament.Wary && d.attack.damage > 0;
				if (v.group != 0) {
					DVec3 from = point;
					if (attacker == kPlayer) from = new DVec3(point.x - dir.x * 2, point.y, point.z - dir.z * 2);
					else {
						Creature a = find(attacker);
						if (a != null) from = a.pos;
					}
					alarmGroup(v, from, attacker, fights && (d.has(kHerd) || d.has(kPack) || d.has(kGuardYoung)));
				}
				if (fights && v.mode == Mode.Warn) setMode(v, Mode.Idle);
			}
			hits_.Add(e);
		}

		void strike(Creature c, Observer player, Clock clock) {
			SpeciesDef d = lib_.def(c.species);
			float dmg = d.attack.damage * (c.young ? 0.4f : 1.0f) * G.clamp(c.scale, 0.7f, 1.3f);
			DVec3 me = center(c);
			if (c.target == kPlayer) {
				if (!player.present) return;
				var e = new HitEvent();
				e.point = new DVec3(player.pos.x, player.pos.y + 1.0, player.pos.z);
				double l = G.max(1e-6, EcoL.hdist(me, player.pos));
				e.dir = new DVec3((player.pos.x - me.x) / l, 0, (player.pos.z - me.z) / l);
				e.damage = dmg;
				e.type = d.attack.type;
				e.attacker = c.id;
				e.victim = kPlayer;
				e.venom = d.has(kVenom) ? d.attack.venom : 0;
				double k = d.attack.knock * G.clamp(c.scale, 0.7f, 1.3f) * (c.young ? 0.4 : 1.0);
				e.knock = new DVec3(e.dir.x * k, d.attack.toss * (c.young ? 0.4 : 1.0), e.dir.z * k);
				hits_.Add(e);
				return;
			}
			Creature t = findMut(c.target);
			if (t != null && t.alive()) {
				DVec3 tc = center(t);
				double l = G.max(1e-6, EcoL.hdist(me, tc));
				damage(t, dmg, d.attack.type, tc, new DVec3((tc.x - me.x) / l, 0, (tc.z - me.z) / l), c.id, clock);
			}
		}

		// The player strikes an animal. Returns false if there is nothing alive there.
		public bool hit(uint id, float amount, DamageType type, DVec3 point, DVec3 dir, Clock clock) {
			Creature c = findMut(id);
			if (c == null || !c.alive() || c.mode == Mode.Burrowed) return false;
			damage(c, amount, type, point, dir, kPlayer, clock);
			// Your animals that fight join in.
			if (c.alive() && !c.tame)
				foreach (Creature o in creatures_)
					if (o.tame && !o.stay && o.alive() && lib_.def(o.species).fighter() && EcoL.hdist(o.pos, c.pos) < 30) {
						o.target = c.id;
						o.anger = 0;
						setMode(o, Mode.Chase);
					}
			return true;
		}

		// Stuns a living animal for `seconds` (a mace blow): it stops, and an attack it was winding up is lost.
		public void stagger(uint id, float seconds) {
			Creature c = findMut(id);
			if (c == null || !c.alive() || seconds <= 0) return;
			// Big animals shrug it off sooner.
			float size = G.max(1.0f, lib_.def(c.species).health / 60.0f);
			c.stunned = G.max(c.stunned, seconds / MathF.Sqrt(size));
			c.windup = -1;
			c.speed = 0;
		}

		// ---- Acting --------------------------------------------------------------------------------------------------

		void act(Creature c, float dt, Habitat h, Observer player, Clock clock) {
			SpeciesDef d = lib_.def(c.species);
			bool targetPos(ref DVec3 @out) {
				if (c.target == kPlayer) {
					if (!player.present) return false;
					@out = player.pos;
					return true;
				}
				Creature o = find(c.target);
				if (o == null || (!o.alive() && c.mode != Mode.Eat)) return false;
				@out = o.pos;
				return true;
			}
			void face(DVec3 p) {
				float diff = EcoL.wrap(EcoL.yawTo(c.pos, p) - c.yaw);
				c.yaw = EcoL.wrap(c.yaw + G.clamp(diff, -d.turn * dt, d.turn * dt));
			}
			void stop() { c.speed = G.max(0.0f, c.speed - (6 + d.run) * dt); }
			// How far from its front to the target's edge.
			double gap(DVec3 tp) {
				double r = 0.3;
				if (c.target != kPlayer) {
					Creature o = find(c.target);
					if (o != null) {
						r = lib_.def(o.species).width * o.scale * 0.5;
						if (o.pos.y > c.pos.y + (double)d.height * c.scale + 0.5) return 1e9;  // up in the air, or a tree: out of reach
					}
				}
				return EcoL.hdist(c.pos, tp) - d.length * c.scale * 0.5 - r;
			}
			float reach = d.attack.reach;

			// A bird in the air with nothing to fly for comes down.
			if (c.flying && c.alive() && c.mode != Mode.Fly && c.mode != Mode.Flee &&
			    !(c.mode == Mode.Chase && d.has(kSteal) && c.target == kPlayer)) {
				DVec3 at = new DVec3();
				c.dest = landSpot(c, h, c.pos, 10, ref at) ? at : new DVec3(c.pos.x, h.groundY(c.pos.x, c.pos.z), c.pos.z);
				c.perchDest = false;
				setMode(c, Mode.Fly);
				c.hold = 20;
			}

			switch (c.mode) {
				case Mode.Dead:
				case Mode.Burrowed:
					c.speed = 0;
					break;
				case Mode.Idle:
				case Mode.Rest:
				case Mode.Sleep:
				case Mode.Ambush:
				case Mode.Perch:
					stop();
					break;
				case Mode.Fly: {
					if (!c.flying) {
						setMode(c, Mode.Idle);
						break;
					}
					// A flock flies in a V behind its leader: each bird a slot back, out to one side.
					Creature l = leaderOf(c);
					if (l != null && l.flying && EcoL.hdist(l.pos, l.dest) > 5) {
						int i = groupIndex(c);
						double body = G.max(0.5, (double)d.length * c.scale);
						double back = (1 + (i + 1) / 2) * body * 2.2, @out = (double)((i + 1) / 2) * body * 1.6 * (i % 2 != 0 ? 1 : -1);
						double sy = MathF.Sin(l.yaw), cy = MathF.Cos(l.yaw);
						c.dest = l.dest;
						steerAir(c, dt, h, new DVec3(l.pos.x - sy * back + cy * @out, l.pos.y, l.pos.z - cy * back - sy * @out), d.fly, true);
						break;
					}
					flyTo(c, dt, h, d.fly);
					break;
				}
				case Mode.Graze:
					// Nose down, a step now and then.
					if (G.fmod(c.modeTime, 5.0f) < 1.2f) steer(c, dt, h, EcoL.ahead(c.pos, c.yaw + 0.3f * (float)c.avoid, 2), d.walk * 0.35f);
					else stop();
					break;
				case Mode.Browse:
				case Mode.Forage:
					if (EcoL.hdist(c.pos, c.goal) > d.length * c.scale * 0.5 + 0.9) steer(c, dt, h, c.goal, d.walk);
					else {
						stop();
						if (EcoL.hdist(c.pos, c.goal) > 0.2) face(c.goal);
					}
					if (c.speed < 0.05f && c.modeTime > 8 && EcoL.hdist(c.pos, c.goal) > 3) c.hold = 0;  // can't get there
					break;
				case Mode.Wander:
					if (EcoL.hdist(c.pos, c.goal) < 1.5 || (c.modeTime > 4 && c.speed < 0.05f)) {
						setMode(c, Mode.Idle);
						c.hold = 1 + rand(c) * 3;
					} else {
						steer(c, dt, h, c.goal, d.walk);
					}
					break;
				case Mode.Follow: {
					DVec3 tp = new DVec3();
					if (!targetPos(ref tp)) {
						setMode(c, Mode.Idle);
						break;
					}
					double td = EcoL.hdist(c.pos, tp);
					if (c.target == kPlayer && (c.tame || c.lured)) {  // close: to take the food, or to keep up with you
						double close = c.tame ? 2.4 : 1.7;
						if (td > close + 0.5) steer(c, dt, h, tp, td > 7 ? G.min(d.run, 7.5f) : G.min(d.run, G.max(d.walk * 1.4f, 2.6f)));
						else {
							stop();
							face(tp);
						}
					} else if (c.target == kPlayer) {  // curious: watch from a distance
						if (td > 18) steer(c, dt, h, tp, d.walk);
						else if (td < 11) steer(c, dt, h, tp, d.walk, true);
						else {
							stop();
							face(tp);
						}
					} else if (td > 3 + groupSize(c.group) * 0.5) {
						steer(c, dt, h, tp, td > 15 ? d.run * 0.7f : d.walk * 1.2f);
					} else {
						setMode(c, Mode.Idle);
						c.hold = 1;
					}
					break;
				}
				case Mode.Alert:
				case Mode.Freeze:
				case Mode.Warn: {
					stop();
					DVec3 tp = new DVec3();
					if (targetPos(ref tp)) face(tp);
					if (c.mode == Mode.Alert && c.modeTime > 1.0f) {
						if (targetPos(ref tp)) {
							c.goal = tp;
							alarmGroup(c, tp, c.target, false);
						}
						setMode(c, Mode.Flee);
					}
					if (c.mode == Mode.Freeze && targetPos(ref tp) && (EcoL.hdist(tp, c.pos) < 6 || c.modeTime > 7)) {
						c.goal = tp;
						setMode(c, Mode.Flee);
					}
					break;
				}
				case Mode.Flee: {
					DVec3 tp = new DVec3();
					if (targetPos(ref tp)) c.goal = tp;
					if (c.flying) {
						flyTo(c, dt, h, d.fly);
						break;
					}
					if (d.flies()) {  // bursts into the air
						fleeFlight(c, h, c.goal);
						break;
					}
					// Prey sprints, then tires; hunters that keep going catch it.
					float tire = c.modeTime < 6 ? 1.0f : G.max(0.55f, 1.0f - (c.modeTime - 6) * 0.07f);
					steer(c, dt, h, c.goal, d.run * tire, true);
					break;
				}
				case Mode.Retreat: {
					DVec3 tp = new DVec3();
					if (targetPos(ref tp)) c.goal = tp;
					steer(c, dt, h, c.goal, d.walk * 1.6f, true);
					if (c.modeTime > 3.5f) {
						c.anger = 0;
						setMode(c, Mode.Idle);
					}
					break;
				}
				case Mode.Stalk: {
					DVec3 tp = new DVec3();
					if (!targetPos(ref tp)) {
						setMode(c, Mode.Idle);
						break;
					}
					if (EcoL.hdist(tp, c.pos) < 11) setMode(c, Mode.Chase);
					else steer(c, dt, h, tp, d.walk * 0.55f);
					break;
				}
				case Mode.Chase:
				case Mode.Charge: {
					DVec3 tp = new DVec3();
					if (!targetPos(ref tp)) {
						setMode(c, Mode.Idle);
						break;
					}
					// A seagull after the food in your hand: swoops in, snatches it and makes off.
					if (d.has(kSteal) && c.target == kPlayer) {
						if (!c.flying) takeOff(c);
						var aim = new DVec3(tp.x, tp.y + 1.3, tp.z);
						steerAir(c, dt, h, aim, d.fly, true);
						if (G.hypot(EcoL.hdist(c.pos, aim), c.pos.y - aim.y) < 1.8 && player.heldFood) {
							thefts_.Add(c.id);
							c.cooldown = 35;
							c.hunger = 0;
							c.goal = tp;
							fleeFlight(c, h, tp);
							setMode(c, Mode.Flee);
						}
						break;
					}
					double g = gap(tp);
					if (g <= reach) {
						setMode(c, Mode.Attack);
						break;
					}
					// Pack members come at the prey from the sides.
					DVec3 aimAt = tp;
					if (d.has(kPack) && !c.leader && g > 4) {
						int i = groupIndex(c);
						float side = (i % 2 != 0 ? 1.0f : -1.0f) * (1.0f + (float)(i / 2) * 0.6f);
						float a = EcoL.yawTo(c.pos, tp) + (float)EcoL.kPi * 0.5f;
						aimAt = new DVec3(tp.x + MathF.Sin(a) * side * 3, tp.y, tp.z + MathF.Cos(a) * side * 3);
					}
					float speed = d.run * (c.mode == Mode.Charge ? 1.1f : 1.0f);
					if (d.has(kPounce) && g < 3) speed *= 1.4f;
					if (c.young) speed *= 0.8f;
					steer(c, dt, h, aimAt, speed);
					if (c.mode == Mode.Charge && c.modeTime > 5) setMode(c, Mode.Chase);
					if (c.target != kPlayer && c.modeTime > 25) setMode(c, Mode.Idle);  // gave up the hunt
					break;
				}
				case Mode.Attack: {
					DVec3 tp = new DVec3();
					if (!targetPos(ref tp)) {
						setMode(c, Mode.Idle);
						break;
					}
					double g = gap(tp);
					// A kicker turns its back on you and lashes out behind; the rest keep up with a target that's running and
					// lunge into the blow.
					bool kick = d.attack.style == AttackStyle.Kick;
					float off = Math.Abs(EcoL.wrap(EcoL.yawTo(c.pos, tp) - c.yaw));
					if (kick) {
						stop();
						var away = new DVec3(2 * c.pos.x - tp.x, c.pos.y, 2 * c.pos.z - tp.z);
						if (c.windup < 0) face(away);
						off = Math.Abs(EcoL.wrap(EcoL.yawTo(c.pos, tp) + (float)EcoL.kPi - c.yaw));
					} else if (g > reach * 0.5) {
						steer(c, dt, h, tp, G.min(d.run, (float)(g / G.max(0.1f, d.attack.windup)) + 1.0f));
					} else {
						stop();
						face(tp);
					}
					if (c.windup >= 0) {
						c.windup += dt;
						if (c.windup >= d.attack.windup) {
							if (gap(tp) <= reach + 0.6) strike(c, player, clock);
							c.windup = -1;
							c.struck = 0;
							++c.strikes;
							c.cooldown = d.attack.cooldown;
							// Chargers break off after a hit and come round again.
							if (d.has(kCharge) && c.target == kPlayer) {
								setMode(c, Mode.Retreat);
								c.goal = tp;
							}
						}
					} else if (g > reach + 1.5) {
						setMode(c, Mode.Chase);
					} else if (c.cooldown <= 0 && off < 0.7f) {
						c.windup = 0;
					}
					break;
				}
				case Mode.Eat: {
					stop();
					Creature food = find(c.target);
					if (food == null) {
						setMode(c, Mode.Rest);
						c.hold = 10;
						break;
					}
					if (EcoL.hdist(c.pos, food.pos) > d.length * c.scale * 0.5 + 0.8) steer(c, dt, h, food.pos, d.walk);
					else face(food.pos);
					c.hunger = G.max(0.0f, c.hunger - dt / 30.0f);
					break;
				}
			}
		}

		// ---- The frame -----------------------------------------------------------------------------------------------

		public void update(float dt, Habitat h, Observer player, Clock clock) {
			// World time gone by since the last update: normally dt, more when the clock was jumped (sleep, a load).
			double elapsed = lastTime_ < 0 ? (double)dt : G.clamp(clock.time - lastTime_, 0.0, 30.0 * clock.daySeconds);
			lastTime_ = clock.time;
			if (dt <= 0) return;
			dt = G.min(dt, 0.25f);
			spawnCheck_ -= dt;
			if (autoSpawn && spawnCheck_ <= 0) {
				spawnCheck_ = 1.0f;
				spawnRegions(h, player, clock);
			}
			for (int i = 0; i < creatures_.Count; ++i) {
				Creature c = creatures_[i];
				SpeciesDef d = lib_.def(c.species);
				c.modeTime += dt;
				c.hurt = G.max(0.0f, c.hurt - dt);
				c.cooldown = G.max(0.0f, c.cooldown - dt);
				c.struck = G.min(99.0f, c.struck + dt);
				c.warned += dt;
				if (!c.alive()) {
					c.deadTime += dt;
					if (c.flying) {  // shot out of the air: it falls
						c.vy -= 9.8f * dt;
						c.pos.y += (double)c.vy * dt;
						bool wet = h.water(c.pos.x, c.pos.z);
						double floor = wet ? h.waterY(c.pos.x, c.pos.z) : h.groundY(c.pos.x, c.pos.z);
						if (c.pos.y <= floor) {
							c.pos.y = floor;
							c.flying = false;
							c.vy = 0;
							c.swimming = wet;
						}
					}
					continue;
				}
				c.anger = G.max(0.0f, c.anger - dt);
				c.hold = G.max(0.0f, c.hold - dt);
				if (d.hungerHours > 0 && !c.tame) c.hunger = G.min(1.0f, c.hunger + dt / (float)(d.hungerHours * clock.daySeconds / 24.0));
				// Growing up: a young one fills out over the species' growDays (of world time, so a night slept through
				// counts), then counts as an adult.
				if (c.young && d.growDays > 0 && clock.daySeconds > 0) {
					c.grow = G.min(1.0f, c.grow + (float)(elapsed / (d.growDays * clock.daySeconds)));
					c.scale = c.adultScale * (0.6f + 0.4f * c.grow);
					float mh = d.health * (0.5f + 0.5f * c.grow) * (c.tame ? 1.0f : G.max(0.1f, healthScale));
					c.health = G.min(mh, c.health * mh / G.max(0.1f, c.maxHealth));
					c.maxHealth = mh;
					if (c.grow >= 1) c.young = false;
				}
				if (!G.empty(d.wool.item)) c.shorn = c.shornAt >= 0 && clock.time - c.shornAt < (double)d.wool.days * clock.daySeconds;
				if (d.has(kSwim) && !c.flying && !c.perched) c.swimming = h.water(c.pos.x, c.pos.z);
				if (c.stunned > 0) {  // reeling: no thinking, moving or attacking
					c.stunned = G.max(0.0f, c.stunned - dt);
					c.speed = 0;
					c.windup = -1;
					continue;
				}
				c.think -= dt;
				if (c.think <= 0) think(c, h, player, clock);
				act(c, dt, h, player, clock);
				// Walk cycle: about a body length a stride at a walk, longer strides (not just quicker legs) when it runs.
				float stride = G.max(0.25f, d.length * c.scale * 0.9f) * (1 + 0.3f * G.max(0.0f, c.speed - d.walk));
				c.gait = G.fmod(c.gait + c.speed * dt / stride * (float)(2 * EcoL.kPi), (float)(2 * EcoL.kPi));
				// Wingbeats: small birds beat quickly, big ones slowly; a glide is a few slow strokes.
				if (c.flying) {
					float rate = G.clamp(2.2f / (d.length * c.scale + 0.2f), 2.2f, 7.0f);
					c.flap = G.fmod(c.flap + dt * rate * (float)(2 * EcoL.kPi) * (1 - 0.85f * c.glide), (float)(2 * EcoL.kPi));
				} else {
					c.flap = 0;
				}
			}
			// Keep apart from each other.
			for (int i = 0; i < creatures_.Count; ++i)
				for (int j = i + 1; j < creatures_.Count; ++j) {
					Creature a = creatures_[i];
					Creature b = creatures_[j];
					if (!a.alive() || !b.alive() || a.mode == Mode.Burrowed || b.mode == Mode.Burrowed) continue;
					if (a.flying || b.flying || a.perched || b.perched) continue;
					double r = (lib_.def(a.species).width * a.scale + lib_.def(b.species).width * b.scale) * 0.55;
					double dx = b.pos.x - a.pos.x, dz = b.pos.z - a.pos.z, dd = dx * dx + dz * dz;
					if (dd >= r * r || dd < 1e-8) continue;
					double l = Math.Sqrt(dd), push = (r - l) * 0.5 * G.min(1.0, (double)dt * 8);
					var na = new DVec3(a.pos.x - dx / l * push, a.pos.y, a.pos.z - dz / l * push);
					var nb = new DVec3(b.pos.x + dx / l * push, b.pos.y, b.pos.z + dz / l * push);
					if (canStand(a, na, a.pos.y, h)) a.pos = na;
					if (canStand(b, nb, b.pos.y, h)) b.pos = nb;
				}
			// Old carcasses go.
			for (int i = creatures_.Count; i-- > 0;)
				if (!creatures_[i].alive() && creatures_[i].deadTime > carcassSeconds) remove(creatures_[i].id);
			// By day the night's extra prowlers slip away: once they've gone to ground, or when they're out of the way and not
			// after anyone.
			if (clock.daylight())
				for (int i = creatures_.Count; i-- > 0;) {
					Creature c = creatures_[i];
					if (!c.prowler || !c.alive() || c.tame) continue;
					bool away = !player.present || EcoL.hdist(c.pos, player.pos) > 40;
					if (c.mode == Mode.Burrowed || (away && c.mode != Mode.Chase && c.mode != Mode.Attack)) remove(c.id);
				}
		}

		// ---- Queries -------------------------------------------------------------------------------------------------

		// Nearest animal along a ray (dead ones too if `dead`), within maxT metres.
		public bool raycast(DVec3 o, DVec3 dir, double maxT, bool dead, ref uint id, ref double tOut) {
			bool hitAny = false;
			double best = maxT;
			foreach (Creature c in creatures_) {
				if (c.mode == Mode.Burrowed || (!c.alive() && !dead)) continue;
				SpeciesDef d = lib_.def(c.species);
				// The body box, in the animal's own frame (a carcass lies on its side).
				double hw = G.max(0.15, (double)(c.alive() ? d.width : d.height) * c.scale * 0.5);
				double hh = G.max(0.12, (double)(c.alive() ? d.height : d.width) * c.scale * 0.5);
				double hl = G.max(0.15, (double)d.length * c.scale * 0.5);
				DVec3 cc = center(c);
				double s = Math.Sin(-(double)c.yaw), co = Math.Cos(-(double)c.yaw);
				double rx = o.x - cc.x, rz = o.z - cc.z;
				var lo = new DVec3(rx * co + rz * s, o.y - cc.y, -rx * s + rz * co);
				var ld = new DVec3(dir.x * co + dir.z * s, dir.y, -dir.x * s + dir.z * co);
				double[] L = { -hw, -hh, -hl }, H = { hw, hh, hl }, O = { lo.x, lo.y, lo.z }, D = { ld.x, ld.y, ld.z };
				double t0 = 0, t1 = best;
				bool ok = true;
				for (int k = 0; k < 3 && ok; ++k) {
					if (Math.Abs(D[k]) < 1e-12) {
						if (O[k] < L[k] || O[k] > H[k]) ok = false;
						continue;
					}
					double a = (L[k] - O[k]) / D[k], b = (H[k] - O[k]) / D[k];
					if (a > b) G.swap(ref a, ref b);
					t0 = G.max(t0, a);
					t1 = G.min(t1, b);
					if (t0 > t1) ok = false;
				}
				if (ok && t0 < best) {
					best = t0;
					id = c.id;
					hitAny = true;
				}
			}
			if (hitAny) tOut = best;
			return hitAny;
		}

		// Things that happened since the last call.
		public List<HitEvent> takeHits() {
			List<HitEvent> @out = hits_;
			hits_ = new List<HitEvent>();
			return @out;
		}
		public List<Notice> takeNotices() {
			List<Notice> @out = notices_;
			notices_ = new List<Notice>();
			return @out;
		}

		// ---- Saving --------------------------------------------------------------------------------------------------
		// The kills (with times) and the tame animals; wild ones are put back by the regions.

		public void write(json.Writer w) {
			w.beginObject().key("kills").beginArray();
			foreach (var (region, list) in kills_)
				foreach (Kill k in list)
					w.beginArray().value(region.ToString(System.Globalization.CultureInfo.InvariantCulture)).value(lib_.def(k.species).id).value(k.time).endArray();
			w.endArray();
			w.key("tame").beginArray();
			foreach (Creature c in creatures_) {
				if (!c.tame || !c.alive()) continue;
				w.beginObject();
				w.key("species").value(lib_.def(c.species).id).key("name").value(c.name);
				w.key("pos").beginArray().value(c.pos.x).value(c.pos.y).value(c.pos.z).endArray();
				w.key("yaw").value((double)c.yaw).key("scale").value((double)c.scale);
				w.key("health").value((double)c.health).key("maxHealth").value((double)c.maxHealth);
				w.key("young").value(c.young).key("stay").value(c.stay).key("female").value(c.female);
				w.key("stayAt").beginArray().value(c.stayAt.x).value(c.stayAt.y).value(c.stayAt.z).endArray();
				if (c.eggs > 0) w.key("eggs").value(c.eggs);
				if (c.laid >= 0) w.key("laid").value(c.laid);
				if (c.young) w.key("grow").value((double)c.grow).key("adultScale").value((double)c.adultScale);
				if (c.milked >= 0) w.key("milked").value(c.milked);
				if (c.shornAt >= 0) w.key("shornAt").value(c.shornAt);
				w.endObject();
			}
			w.endArray().endObject();
		}

		public void read(json.Value v, ref string warnings) {
			kills_.Clear();
			foreach (json.Value k in v.get("kills").items()) {
				ushort s = lib_.find(k.at(1).asString());
				if (s == kNoSpecies) {
					warnings += "a kill of unknown species " + k.at(1).asString() + " was dropped\n";
					continue;
				}
				recordKill(G.strtoull(k.at(0).asString()), s, k.at(2).asNumber());
			}
			for (int i = creatures_.Count; i-- > 0;)
				if (creatures_[i].tame) remove(creatures_[i].id);
			DVec3 vec(json.Value a, DVec3 def) {
				if (!a.isArray() || a.size() != 3) return def;
				return new DVec3(a.at(0).asNumber(def.x), a.at(1).asNumber(def.y), a.at(2).asNumber(def.z));
			}
			foreach (json.Value t in v.get("tame").items()) {
				string sid = t.str("species");
				ushort s = lib_.find(sid);
				if (s == kNoSpecies) {
					warnings += "a tame animal of unknown species " + sid + " was dropped\n";
					continue;
				}
				DVec3 pos = vec(t.get("pos"), new DVec3());
				uint id = spawn(s, pos, 0, false, t.get("young").asBool(false));
				Creature c = findMut(id);
				c.tame = true;
				c.name = t.str("name", lib_.def(s).name);
				c.yaw = (float)t.number("yaw", 0);
				c.scale = G.clamp((float)t.number("scale", c.scale), 0.2f, 5.0f);
				c.maxHealth = G.max(0.1f, (float)t.number("maxHealth", c.maxHealth));
				c.health = G.clamp((float)t.number("health", c.maxHealth), 0.1f, c.maxHealth);
				c.stay = t.get("stay").asBool(false);
				c.stayAt = vec(t.get("stayAt"), pos);
				c.eggs = (int)G.clamp(t.integer("eggs", 0), 0L, 12L);
				c.laid = t.number("laid", -1);
				c.female = t.get("female").asBool(c.female);
				if (c.young) {
					c.grow = G.clamp((float)t.number("grow", c.grow), 0.0f, 1.0f);
					c.adultScale = G.clamp((float)t.number("adultScale", c.scale / 0.6f), 0.2f, 5.0f);
				}
				c.milked = t.number("milked", -1);
				c.shornAt = t.number("shornAt", -1);
				c.shorn = c.shornAt >= 0;  // the first update settles it against the clock
				c.hunger = 0;
				c.mode = Mode.Idle;
			}
		}

		readonly struct Kill {
			public readonly ushort species;
			public readonly double time;
			public Kill(ushort species, double time) { this.species = species; this.time = time; }
		}

		readonly SpeciesLibrary lib_;
		ulong seed_ = 1;
		readonly List<Creature> creatures_ = new();
		readonly Dictionary<uint, int> byId_ = new();
		uint nextId_ = 1, nextGroup_ = 1;
		// region -> times activated. Walked in libstdc++'s order: the order far regions are put away in decides where
		// their animals' neighbours end up in the list, and the order prowlers come up in decides their ids.
		readonly StdHashMap<ulong, int> active_ = new(StdHash.of);
		readonly Dictionary<ulong, long> prowled_ = new();       // region -> the night its prowlers last came up
		readonly SortedDictionary<ulong, List<Kill>> kills_ = new();
		readonly Dictionary<ulong, sbyte[]> spots_ = new();      // region -> its spots' biomes (-1: water)
		List<HitEvent> hits_ = new();
		List<Notice> notices_ = new();
		List<uint> thefts_ = new();
		float spawnCheck_ = 0;
		double lastTime_ = -1;  // the clock at the last update (-1 before the first)
	}
}

// Ecosystem.cpp's file-local helpers.
static class EcoL {
	internal const double kPi = 3.14159265358979323846;
	internal const ulong kSpawnSalt = 0x5ec1e5UL;

	internal static double hdist(DVec3 a, DVec3 b) => G.hypot(a.x - b.x, a.z - b.z);
	internal static float yawTo(DVec3 from, DVec3 to) => (float)Math.Atan2(to.x - from.x, to.z - from.z);
	internal static float wrap(float a) {
		while (a > (float)kPi) a -= (float)(2 * kPi);
		while (a < -(float)kPi) a += (float)(2 * kPi);
		return a;
	}
	internal static DVec3 ahead(DVec3 p, float yaw, double d) => new DVec3(p.x + MathF.Sin(yaw) * d, p.y, p.z + MathF.Cos(yaw) * d);

	internal static bool hunting(life.Mode m) => m == life.Mode.Stalk || m == life.Mode.Chase || m == life.Mode.Attack || m == life.Mode.Charge;
	internal static bool calm(life.Mode m) =>
		m == life.Mode.Idle || m == life.Mode.Wander || m == life.Mode.Follow || m == life.Mode.Graze || m == life.Mode.Browse ||
		m == life.Mode.Forage || m == life.Mode.Rest || m == life.Mode.Sleep || m == life.Mode.Fly || m == life.Mode.Perch;

	internal static readonly float[] kOffsets = { 0, 0.6f, -0.6f, 1.2f, -1.2f, 1.9f, -1.9f, 2.6f, -2.6f };

	// Names for tame animals, picked by the animal's own dice.
	internal static readonly string[] kPetNames = {
		"Ash",    "Biscuit", "Bramble", "Clover", "Dusty",  "Ember",  "Fern",   "Hazel",
		"Juniper", "Kit",    "Maple",   "Moss",   "Nutmeg", "Oak",    "Pebble", "Pepper",
		"Rowan",  "Rusty",   "Sage",    "Scout",  "Shadow", "Sorrel", "Sparrow", "Thistle",
		"Tumble", "Willow",  "Wren",    "Ziggy",  "Bolt",   "Cinder", "Flint",  "Pippin"
	};

	internal static readonly string[] kModeNames = {
		"idle",  "wander", "follow", "graze",  "browse", "forage", "rest",
		"sleep", "alert",  "freeze", "flee",   "warn",   "stalk",  "chase",
		"charge", "attack", "retreat", "eat",  "burrowed", "ambush", "fly", "perch", "dead"
	};
}
