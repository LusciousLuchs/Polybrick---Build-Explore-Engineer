// src/survival/Farming.cpp. Farming: tilled plots, sowing, watering, growth, frost, fertility and reaping; and the
// skills.
using Life = PolyBrick.life;

namespace PolyBrick;

public static partial class survival {
	// ---- Skills -------------------------------------------------------------------------------------------------------

	public static string skillId(Skill s) => FarmL.kSkillIds[(int)s];

	public static string skillName(Skill s) => FarmL.kSkillNames[(int)s];

	public static string skillBlurb(Skill s) => FarmL.kSkillBlurbs[(int)s];

	public static int skillLevel(float xp) {
		if (xp <= 0) return 0;
		return G.min(kSkillMax, (int)G.floor(G.sqrt(xp / 20.0f)));
	}

	public static float skillNextLevelXp(int level) => 20.0f * (float)((level + 1) * (level + 1));

	public sealed partial class SurvivalWorld {
		public string gainSkill(Skill s, float xp) {
			if (xp <= 0) return "";
			ref float v = ref player_.skills[(int)s];
			int before = survival.skillLevel(v);
			v = G.min(v + xp, skillNextLevelXp(kSkillMax - 1) * 1.5f);
			int after = survival.skillLevel(v);
			if (after > before) return skillName(s) + " " + toStr(after) + "!";
			return "";
		}

		// ---- Plots ----------------------------------------------------------------------------------------------------

		public static bool tillable(world.Mat m) => world.tilled(m) || FarmL.fertilityOf(m) >= 0;

		public static ulong plotKey(long x, long z) {
			long px = floorDiv(x, kPlotSpan) * kPlotSpan, pz = floorDiv(z, kPlotSpan) * kPlotSpan;
			return ((ulong)(uint)px << 32) | (uint)pz;
		}

		public static ulong cropFeatureId(ulong key) => key ^ FarmL.kCropIdMark;

		public static bool isCropFeature(ulong id) {
			// Cell coordinates stay well inside 2^29, so bits 29..31 of each half are all set or all clear for the
			// generator's ids (grid cells) and plot keys alike; a crop id has bit 30 flipped, which neither can have.
			static uint half(uint v) => (v >> 29) & 7;
			uint hi = (uint)(id >> 32), lo = (uint)id;
			return (half(hi) == 2 || half(hi) == 5) && (half(lo) == 2 || half(lo) == 5);
		}

		public Plot plotOfFeature(ulong id) {
			if (!isCropFeature(id)) return null;
			if (!plots_.TryGetValue(id ^ FarmL.kCropIdMark, out Plot p)) return null;
			return p.bare() ? null : p;
		}

		public Plot plotAt(world.CellPos c) {
			if (plots_.Count == 0) return null;
			if (!plots_.TryGetValue(plotKey(c.x, c.z), out Plot p)) return null;
			return (c.y == p.cell.y || c.y == p.cell.y + 1) ? p : null;
		}

		public int cropStage(Plot p) {
			if (p.perennial) {
				if (p.growth >= 1) return p.fruit ? 3 : 2;  // grown; in fruit
				return p.growth >= 0.35f ? 1 : 0;           // planted; young
			}
			if (p.growth >= 1) return 3;
			if (p.growth >= 0.6f) return 2;
			if (p.growth >= 0.25f) return 1;
			return 0;
		}

		void cropFeature(Plot p, ref world.Feature f) {
			ulong key = plotKey(p.cell.x, p.cell.z);
			f = new world.Feature();
			f.id = cropFeatureId(key);
			f.def = cropDefs_[p.crop][cropStage(p)];
			f.x = (p.cell.x + 1) * FarmL.kCellM;
			f.z = (p.cell.z + 1) * FarmL.kCellM;
			f.y = (p.cell.y + 1) * kPlateM;
			f.yaw = (float)(noise.unit(noise.mix64(key)) * 6.283185307179586);
			f.scale = 1;
			world.Column col = terrain_.column(p.cell.x, p.cell.z);
			f.biome = col.biome;
			f.temperature = col.temperature;
			f.leaves = p.dead ? world.LeafStage.Bare : world.LeafStage.Green;
			if (p.perennial && !p.dead) {
				// A bush or tree keeps its own seasons: bare in winter unless it's evergreen.
				Calendar cal = calendar();
				f.leaves = world.leafStage(features_.def(f.def).foliage, col.biome, world.dailyMeanTemperature(col, cal.dayFraction), (int)cal.season);
			}
			f.inSeason = world.kAllSeasons;
		}

		void setPlotCells(Plot p) {
			world.Mat m = p.water > 0 ? world.Mat.TilledWet : world.Mat.Tilled;
			for (int dx = 0; dx < kPlotSpan; ++dx)
				for (int dz = 0; dz < kPlotSpan; ++dz)
					if (terrain_.cell(p.cell.x + dx, p.cell.y, p.cell.z + dz) != m)
						terrain_.setCell(p.cell.x + dx, p.cell.y, p.cell.z + dz, m);
		}

		void dropPlot(ulong key) {
			if (!plots_.TryGetValue(key, out Plot p)) return;
			plots_.Remove(key);
			// Whatever earth is left of it is plain dirt again.
			for (int dx = 0; dx < kPlotSpan; ++dx)
				for (int dz = 0; dz < kPlotSpan; ++dz)
					if (world.tilled(terrain_.cell(p.cell.x + dx, p.cell.y, p.cell.z + dz)))
						terrain_.setCell(p.cell.x + dx, p.cell.y, p.cell.z + dz, world.Mat.Dirt);
			habitat_.forgetChunk(world.chunkKey(floorDiv(p.cell.x, world.kChunkCells), floorDiv(p.cell.z, world.kChunkCells)));
		}

		public float dailyMeanAt(DVec3 pos, int dayIndex) {
			double d = daySeconds();
			return 0.5f * (airTemperatureAt(pos, (dayIndex + 0.5) * d) + airTemperatureAt(pos, (dayIndex + 1.0) * d));
		}

		public float dailyLowAt(DVec3 pos, int dayIndex) => airTemperatureAt(pos, (dayIndex + 1.0) * daySeconds());

		public string plotText(Plot p) {
			string s;
			if (p.bare()) {
				s = "Tilled earth";
			} else {
				CropDef c = rules_.crop(p.crop);
				s = c.name;
				if (p.dead) s += ", dead";
				else if (p.perennial && p.grown()) {
					if (p.fruit) s += p.ripeDays > kOverripeDays ? ", fruit going over" : ", in fruit";
					else s += ", grown, " + perennialNote(p);
				} else if (p.ripe()) s += p.ripeDays > kOverripeDays ? ", gone over" : ", ripe";
				else s += (p.perennial ? ", young" : "") + ", day " + toStr(G.min(c.days, (int)G.floor(p.growth * c.days) + 1)) + " of " + toStr(c.days);
			}
			if (p.nearWater) s += ", by water";
			else if (p.water > 0) s += ", watered";
			else s += p.bare() || (p.perennial && p.grown()) ? ", dry" : (", dry " + toStr(p.dryDays) + " of " + toStr(kDryDaysToDie) + " days");
			s += p.fertility >= 60 ? ", fertile" : p.fertility >= 30 ? ", middling earth" : ", poor earth";
			return s;
		}

		// ---- Tilling --------------------------------------------------------------------------------------------------

		public Result canTill(world.CellPos c) {
			float seconds = 0;
			return canTill(c, ref seconds);
		}

		public Result canTill(world.CellPos c, ref float seconds) {
			if (player_.dead) return Result.no("");
			int slot = player_.inv.bestTool("hoe");
			if (slot < 0) return Result.no("Needs a hoe");
			world.Mat aimed = terrain_.cell(c.x, c.y, c.z);
			if (aimed == world.Mat.Air) return Result.no("Nothing to till");
			if (!inReach(new DVec3((c.x + 0.5) * FarmL.kCellM, (c.y + 1) * kPlateM, (c.z + 0.5) * FarmL.kCellM))) return Result.no("Too far away");
			ulong key = plotKey(c.x, c.z);
			var corner = new world.CellPos(floorDiv(c.x, kPlotSpan) * kPlotSpan, c.y, floorDiv(c.z, kPlotSpan) * kPlotSpan);
			string grub = "";  // a live perennial to grub up
			if (plots_.TryGetValue(key, out Plot p) && p.cell.y == c.y) {
				if (p.bare()) return Result.no("Already tilled");
				if (!p.dead) {
					if (!p.perennial) return Result.no("Harvest the " + FarmL.lowerName(rules_.crop(p.crop).name) + " first");
					if (p.fruit) return Result.no("Pick the fruit first");
					grub = FarmL.lowerName(rules_.crop(p.crop).name);
				}
			}
			if (c.y < 0) return Result.no("Too wet to till");
			// Every cell of the plot: the top of its column, level with the aimed one, of earth or grass.
			for (int dx = 0; dx < kPlotSpan; ++dx)
				for (int dz = 0; dz < kPlotSpan; ++dz) {
					long x = corner.x + dx, z = corner.z + dz;
					if (terrain_.surfaceY(x, z) != c.y + 1) return Result.no("The ground isn't level");
					world.Mat m = terrain_.cell(x, c.y, z);
					if (!world.tilled(m) && FarmL.fertilityOf(m) < 0)
						return Result.no(world.matInfo(m).name + " can't be tilled");
					if (terrain_.water(x, c.y + 1, z)) return Result.no("Too wet to till");
				}
			// Not frozen: snow lying on it, or a freezing day.
			var mid = new DVec3((corner.x + 1) * FarmL.kCellM, (c.y + 1) * kPlateM, (corner.z + 1) * FarmL.kCellM);
			if (world.snowy(corner.x, corner.z, terrain_.column(corner.x, corner.z), snowYear()) ||
			    dailyMeanAt(mid, (int)G.floor(time_ / daySeconds())) <= 0)
				return Result.no("The ground is frozen");
			// Nothing built on it, and no tree or rock in it (small plants are cleared by the hoe).
			var b = new Blockers();
			gatherBlockers(corner, new world.CellPos(corner.x + kPlotSpan - 1, c.y, corner.z + kPlotSpan - 1), b);
			b.features.RemoveAll(f => features_.def(f.def).radius <= 0);
			string why = "";
			for (int dx = 0; dx < kPlotSpan; ++dx)
				for (int dz = 0; dz < kPlotSpan; ++dz)
					if (blockedBy(b, new world.CellPos(corner.x + dx, c.y, corner.z + dz), ref why)) return Result.no(why);
			ToolInfo t = rules_.item(player_.inv.slots[slot].item).tool;
			float s = kTillSeconds / t.speed;
			if (!empty(grub)) s *= 2;
			if (player_.needs.stamina < 5) s *= 1.5f;
			s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);
			seconds = s;
			if (!empty(grub)) return Result.yes("Grub up the " + grub + " (" + FarmL.fmtSecs(s) + ")");
			return Result.yes("Till a plot (" + FarmL.fmtSecs(s) + ")");
		}

		public Result till(world.CellPos c) {
			Result r = canTill(c);
			if (!r.ok) return r;
			r.message = "";
			int slot = player_.inv.bestTool("hoe");
			if (player_.inv.wear(slot, wearAmount())) r.message = "Your hoe broke! ";
			ulong key = plotKey(c.x, c.z);
			var corner = new world.CellPos(floorDiv(c.x, kPlotSpan) * kPlotSpan, c.y, floorDiv(c.z, kPlotSpan) * kPlotSpan);
			var p = new Plot();
			bool cleared = false;
			string grubbed = "";
			if (plots_.TryGetValue(key, out Plot old)) {
				p = old.Clone();  // a dead crop (or a perennial grubbed up): cleared, the earth as it was
				cleared = !p.bare();
				if (cleared && !p.dead) grubbed = FarmL.lowerName(rules_.crop(p.crop).name);
				p.crop = kNoCrop;
				p.growth = 0;
				p.ripeDays = p.dryDays = 0;
				p.dead = false;
				p.perennial = p.fruit = false;
			} else {
				p.cell = corner;
				float fert = 0;
				for (int dx = 0; dx < kPlotSpan; ++dx)
					for (int dz = 0; dz < kPlotSpan; ++dz) {
						world.Mat m = terrain_.cell(corner.x + dx, c.y, corner.z + dz);
						fert += world.tilled(m) ? 60.0f : FarmL.fertilityOf(m);
					}
				p.fertility = fert / (float)(kPlotSpan * kPlotSpan);
				p.water = 0;
				p.day = (int)G.floor(time_ / daySeconds());
				// Water close by, no higher than the plot, keeps it wet.
				p.nearWater = false;
				if (c.y <= kPlotWaterRise)
					for (long dx = -kPlotWaterCells; dx <= kPlotWaterCells && !p.nearWater; ++dx)
						for (long dz = -kPlotWaterCells; dz <= kPlotWaterCells && !p.nearWater; ++dz)
							p.nearWater = terrain_.water(corner.x + dx, -1, corner.z + dz);
				if (p.nearWater) p.water = 2;
			}
			plots_[key] = p;
			setPlotCells(p);
			habitat_.forgetChunk(world.chunkKey(floorDiv(corner.x, world.kChunkCells), floorDiv(corner.z, world.kChunkCells)));
			player_.needs.stamina = G.max(0.0f, player_.needs.stamina - 4.0f);
			string up = gainSkill(Skill.Farming, 3);
			r.message += !empty(grubbed) ? "Grubbed up the " + grubbed : cleared ? "Cleared the plot" : (p.nearWater ? "Tilled a plot by the water" : "Tilled a plot");
			if (!empty(up)) r.message += ". " + up;
			return r;
		}

		// ---- Sowing and watering --------------------------------------------------------------------------------------

		public Result canSow(world.CellPos c, int slot) {
			if (player_.dead || slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ItemStack s = player_.inv.slots[slot];
			if (s.empty()) return Result.no("");
			CropIndex ci = rules_.cropForSeed(s.item);
			if (ci == kNoCrop) return Result.no("That can't be sown");
			Plot p = plotAt(c);
			if (p == null) return Result.no("Sow on tilled earth");
			if (!inReach(new DVec3((p.cell.x + 1) * FarmL.kCellM, (p.cell.y + 1) * kPlateM, (p.cell.z + 1) * FarmL.kCellM))) return Result.no("Too far away");
			CropDef crop = rules_.crop(ci);
			if (!p.bare()) {
				if (p.dead) return Result.no("Clear the dead " + FarmL.lowerName(rules_.crop(p.crop).name) + " first (till it, or harvest it)");
				return Result.no(rules_.crop(p.crop).name + " is growing there");
			}
			var mid = new DVec3((p.cell.x + 1) * FarmL.kCellM, (p.cell.y + 1) * kPlateM, (p.cell.z + 1) * FarmL.kCellM);
			float mean = dailyMeanAt(mid, (int)G.floor(time_ / daySeconds()));
			if (mean < crop.tempMin) return Result.no("Too cold to " + (crop.perennial ? "plant " : "sow ") + FarmL.lowerName(crop.name) + " (" + toStr((int)crop.tempMin) + " C or more by day)");
			if (mean > crop.tempMax) return Result.no("Too hot to " + (crop.perennial ? "plant " : "sow ") + FarmL.lowerName(crop.name));
			if (crop.perennial) return Result.yes("Plant " + FarmL.withArticle(FarmL.lowerName(crop.name)));
			return Result.yes("Sow " + FarmL.lowerName(crop.name));
		}

		public Result sow(world.CellPos c, int slot) {
			Result r = canSow(c, slot);
			if (!r.ok) return r;
			ref ItemStack s = ref player_.inv.slots[slot];
			CropIndex ci = rules_.cropForSeed(s.item);
			Plot p = plots_[plotKey(c.x, c.z)];
			CropDef crop = rules_.crop(ci);
			p.crop = ci;
			p.growth = 0;
			p.ripeDays = p.dryDays = 0;
			p.dead = false;
			p.perennial = crop.perennial;
			p.fruit = false;
			p.fruitedDay = p.blightDay = -1;
			p.chilled = true;  // a sapling from the nursery has had its winter
			if (--s.count <= 0) s = new ItemStack();
			habitat_.forgetChunk(world.chunkKey(floorDiv(p.cell.x, world.kChunkCells), floorDiv(p.cell.z, world.kChunkCells)));
			if (crop.perennial)
				r.message = "Planted " + FarmL.withArticle(FarmL.lowerName(crop.name)) + ": " + toStr(crop.days) + " days to grow, then it bears " + FarmL.seasonList(crop.fruitSeasons);
			else
				r.message = "Sowed " + FarmL.lowerName(crop.name) + ": " + toStr(crop.days) + " days to ripen";
			if (p.water <= 0) r.message += ". The earth is dry: water it";
			string up = gainSkill(Skill.Farming, 1);
			if (!empty(up)) r.message += ". " + up;
			return r;
		}

		public Result canWater(world.CellPos c, int slot) {
			if (player_.dead || slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ItemStack s = player_.inv.slots[slot];
			ItemIndex full = rules_.findItem("pb:pot_of_water");
			if (s.empty() || s.item != full) return Result.no("Needs a pot of water");
			Plot p = plotAt(c);
			if (p == null) return Result.no("Nothing there to water");
			if (!inReach(new DVec3((p.cell.x + 1) * FarmL.kCellM, (p.cell.y + 1) * kPlateM, (p.cell.z + 1) * FarmL.kCellM))) return Result.no("Too far away");
			if (p.nearWater) return Result.no("The water keeps it wet");
			float need = p.bare() ? 2.0f : rules_.crop(p.crop).wetDays;
			if (p.water >= need * 0.75f) return Result.no("Still wet");
			return Result.yes("Water the plot");
		}

		public Result water(world.CellPos c, int slot) {
			Result r = canWater(c, slot);
			if (!r.ok) return r;
			ref ItemStack s = ref player_.inv.slots[slot];
			ItemIndex back = rules_.item(s.item).returns;
			Plot p = plots_[plotKey(c.x, c.z)];
			p.water = p.bare() ? 2.0f : rules_.crop(p.crop).wetDays;
			p.dryDays = 0;
			setPlotCells(p);
			if (--s.count <= 0) s = new ItemStack();
			if (back != kNoItem && player_.inv.add(back, 1) > 0) {
				player_.handOutput.items.TryGetValue(back, out int n);
				player_.handOutput.items[back] = n + 1;
			}
			r.message = "Watered the plot";
			if (!p.bare()) r.message += ": wet for " + toStr((int)G.ceil(p.water)) + " days";
			return r;
		}

		public Result canFertilize(world.CellPos c, int slot) {
			if (player_.dead || slot < 0 || slot >= Inventory.kSlots) return Result.no("");
			ItemStack s = player_.inv.slots[slot];
			if (s.empty() || rules_.item(s.item).id != "pb:compost") return Result.no("Needs compost");
			Plot p = plotAt(c);
			if (p == null) return Result.no("Nothing there to feed");
			if (!inReach(new DVec3((p.cell.x + 1) * FarmL.kCellM, (p.cell.y + 1) * kPlateM, (p.cell.z + 1) * FarmL.kCellM))) return Result.no("Too far away");
			if (p.fertility >= 99.5f) return Result.no("The earth is as rich as it gets");
			return Result.yes("Feed the earth");
		}

		public Result fertilize(world.CellPos c, int slot) {
			Result r = canFertilize(c, slot);
			if (!r.ok) return r;
			ref ItemStack s = ref player_.inv.slots[slot];
			if (--s.count <= 0) s = new ItemStack();
			Plot p = plots_[plotKey(c.x, c.z)];
			p.fertility = G.min(100.0f, p.fertility + kCompostFertility);
			r.message = "Fed the earth: " + (p.fertility >= 60 ? "fertile" : p.fertility >= 30 ? "middling" : "still poor") +
			            " (" + toStr((int)G.lround(p.fertility)) + " of 100)";
			string up = gainSkill(Skill.Farming, 1);
			if (!empty(up)) r.message += ". " + up;
			return r;
		}

		// ---- Reaping --------------------------------------------------------------------------------------------------

		int sickleNeighbours(Plot p, List<ulong> keys) {
			if (p.bare() || rules_.crop(p.crop).kind != "grain" || player_.inv.bestTool("sickle") < 0) return 0;
			int n = 0;
			for (int dx = -1; dx <= 1; ++dx)
				for (int dz = -1; dz <= 1; ++dz) {
					if (dx == 0 && dz == 0) continue;
					ulong key = plotKey(p.cell.x + dx * kPlotSpan, p.cell.z + dz * kPlotSpan);
					if (!plots_.TryGetValue(key, out Plot other) || !FarmL.sickleTakes(p, other, rules_.crops())) continue;
					++n;
					if (keys != null) keys.Add(key);
				}
			return n;
		}

		Result canReap(ulong id) {
			float seconds = 0;
			return canReap(id, ref seconds);
		}

		Result canReap(ulong id, ref float seconds) {
			if (player_.dead) return Result.no("");
			Plot p = plotOfFeature(id);
			if (p == null) return Result.no("Nothing there");
			CropDef crop = rules_.crop(p.crop);
			var mid = new DVec3((p.cell.x + 1) * FarmL.kCellM, (p.cell.y + 1) * kPlateM, (p.cell.z + 1) * FarmL.kCellM);
			if (!inReach(mid)) return Result.no("Too far away");
			if (!p.dead && p.perennial && p.grown() && !p.fruit) return Result.no(crop.name + ": " + perennialNote(p));
			if (!p.dead && !p.ripe()) {
				int left = G.max(1, (int)G.ceil((1.0f - p.growth) * (float)crop.days));
				return Result.no(crop.name + ": " + toStr(left) + (left == 1 ? " day" : " days") + " to go" + (p.perennial ? " before it can bear" : ""));
			}
			float s = kReapSeconds;
			if (p.perennial || p.dead) {
				// Picking fruit, or clearing: no blade helps.
			} else {
				int sickle = player_.inv.bestTool("sickle");
				if (sickle >= 0) {
					s /= rules_.item(player_.inv.slots[sickle].item).tool.speed * 1.6f;
				} else {
					int knife = player_.inv.bestTool("knife");
					if (knife >= 0) s /= rules_.item(player_.inv.slots[knife].item).tool.speed * 1.25f;
				}
			}
			if (player_.needs.stamina < 5) s *= 1.5f;
			s /= dietState(player_.needs).work * tipsyWork(player_.tipsy);
			seconds = s;
			string what;
			if (p.dead) what = "Clear the dead " + FarmL.lowerName(crop.name);
			else if (p.perennial) what = "Pick the " + (crop.yields.Count == 0 ? "fruit" : FarmL.lowerName(rules_.item(crop.yields[0].item).name));
			else what = "Reap the " + FarmL.lowerName(crop.name);
			int more = sickleNeighbours(p, null);
			if (more > 0) what += " and " + toStr(more) + " more";
			return Result.yes(what + " (" + FarmL.fmtSecs(s) + ")");
		}

		// Reaps one plot: its yields go to the pack (or the hand tray), tallied in `got`; the plot is left bare.
		void reapPlot(ulong key, SortedDictionary<ItemIndex, int> got, ref bool over, ref string levelUp) {
			Plot p = plots_[key];
			CropDef crop = rules_.crop(p.crop);
			ulong id = cropFeatureId(key);
			if (p.dead) {
				levelUp = gainSkill(Skill.Farming, 1);
			} else {
				float f = skillFraction(Skill.Farming);
				float scale = 1.0f + kFarmingYield * f;
				if (p.ripeDays > kOverripeDays) {
					scale *= 0.5f;
					over = true;
				}
				if (p.fertility < 30) scale *= 0.5f;
				for (int i = 0; i < crop.yields.Count; ++i) {
					CropYield y = crop.yields[i];
					ItemIndex item = y.item;
					if (item == kNoItem) continue;
					ulong h = rollSeed(id ^ ((ulong)i << 56), rolls_);
					float n = (float)y.min + (float)(noise.unit(h) * (double)(y.max - y.min + 1));
					n = G.clamp(G.floor(n), (float)y.min, (float)y.max) * scale;
					int count = (int)G.floor(n);
					if (noise.unit(noise.mix64(h)) < (double)(n - (float)count)) ++count;
					if (count <= 0) continue;
					int overflow = player_.inv.add(item, count);
					if (overflow > 0) {
						player_.handOutput.items.TryGetValue(item, out int had);
						player_.handOutput.items[item] = had + overflow;
					}
					got.TryGetValue(item, out int sum);
					got[item] = sum + count;
				}
				++rolls_;
				p.fertility = G.clamp(p.fertility - (float)crop.fertilityTake * (1.0f - kFarmingYield * f) + (float)crop.fertilityGive, 0.0f, 100.0f);
				string up = gainSkill(Skill.Farming, 5);
				if (!empty(up)) levelUp = up;
				if (crop.perennial) {
					// Picked: the plant stays, to bear again next season.
					p.fruit = false;
					p.ripeDays = 0;
					habitat_.forgetChunk(world.chunkKey(floorDiv(p.cell.x, world.kChunkCells), floorDiv(p.cell.z, world.kChunkCells)));
					return;
				}
			}
			p.crop = kNoCrop;
			p.growth = 0;
			p.ripeDays = p.dryDays = 0;
			p.dead = false;
			p.perennial = p.fruit = false;
			habitat_.forgetChunk(world.chunkKey(floorDiv(p.cell.x, world.kChunkCells), floorDiv(p.cell.z, world.kChunkCells)));
		}

		string perennialNote(Plot p) {
			if (p.bare() || !p.perennial) return "";
			CropDef crop = rules_.crop(p.crop);
			if (p.dead) return "dead";
			if (p.fruit) return "in fruit";
			if (p.growth < 1) return "young";
			int today = (int)G.floor(time_ / daySeconds());
			Calendar cal = calendarAt((today + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
			bool tropic = world.tropical(terrain_.column(p.cell.x, p.cell.z).biome);
			if (p.blightDay >= 0 && today < p.blightDay + kBlossomDays + cal.seasonDays) return "a late frost took the blossom";
			if (crop.chill && !p.chilled) return "needs a freezing night before it bears again";
			if (!tropic && (crop.fruitSeasons & (byte)(1 << (int)cal.season)) == 0) return "bears " + FarmL.seasonList(crop.fruitSeasons);
			if (p.fruitedDay >= 0 && today - p.fruitedDay < cal.seasonDays) return "picked this season";
			if (p.water <= 0 && !p.nearWater) return "dry: water it and it sets fruit";
			return "setting fruit";
		}

		Result reap(ulong id) {
			Result r = canReap(id);
			if (!r.ok) return r;
			ulong key = id ^ FarmL.kCropIdMark;
			Plot aimed = plots_[key];
			CropDef crop = rules_.crop(aimed.crop);
			bool wasDead = aimed.dead;
			var keys = new List<ulong> { key };
			sickleNeighbours(aimed, keys);
			int sickle = player_.inv.bestTool("sickle");
			var got = new SortedDictionary<ItemIndex, int>();
			bool over = false, broke = false;
			string levelUp = "";
			int plotsReaped = 0;
			foreach (ulong k in keys) {
				if (plotsReaped > 0 && broke) break;  // the sickle went: the rest stands
				reapPlot(k, got, ref over, ref levelUp);
				++plotsReaped;
				player_.needs.stamina = G.max(0.0f, player_.needs.stamina - (plotsReaped == 1 ? 4.0f : 2.0f));
				if (sickle >= 0 && keys.Count > 1 && player_.inv.wear(sickle, wearAmount())) broke = true;
			}
			string s = "";
			foreach (var kv in got) {
				if (!empty(s)) s += ", ";
				s += toStr(kv.Value) + " " + rules_.item(kv.Key).name;
			}
			if (got.Count == 0) r.message = wasDead && plotsReaped == 1 ? "Cleared the dead " + FarmL.lowerName(crop.name) : "Nothing worth keeping";
			else r.message = "+ " + s;
			if (plotsReaped > 1) r.message += " (" + toStr(plotsReaped) + " plots)";
			if (over) r.message += " (some had gone over)";
			if (broke) r.message += ". Your sickle broke!";
			if (!empty(levelUp)) r.message += ". " + levelUp;
			return r;
		}

		// ---- Growth ---------------------------------------------------------------------------------------------------

		void updatePlots() {
			int today = (int)G.floor(time_ / daySeconds());
			foreach (var kv in plots_.items()) {
				Plot p = kv.Value;
				if (p.day >= today) continue;
				var mid = new DVec3((p.cell.x + 1) * FarmL.kCellM, (p.cell.y + 1) * kPlateM, (p.cell.z + 1) * FarmL.kCellM);
				bool wasWet = p.water > 0;
				bool tropic = p.perennial && world.tropical(terrain_.column(p.cell.x, p.cell.z).biome);
				for (; p.day < today; ++p.day) {
					int d = p.day;  // the day that has just ended
					if (p.nearWater) {
						p.water = G.max(p.water, 2.0f);
						p.dryDays = 0;
					} else {
						p.water = G.max(0.0f, p.water - 1.0f);
					}
					if (p.bare()) {
						p.fertility = G.min(100.0f, G.max(p.fertility, G.min(60.0f, p.fertility + 3.0f)));  // lying fallow
						continue;
					}
					if (p.dead) continue;
					CropDef crop = rules_.crop(p.crop);
					float low = dailyLowAt(mid, d);
					// Frost.
					if (!crop.overwinters && low < crop.killBelow) {
						p.dead = true;
						continue;
					}
					if (crop.perennial && low < 0) {
						p.chilled = true;  // the cold apples need between crops
						// A freezing night in the days before an early-blossoming tree's season takes that crop.
						if (crop.lateFrost && p.growth >= 1) {
							Calendar now = calendarAt((d + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
							Calendar soon = calendarAt((d + kBlossomDays + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
							if ((crop.fruitSeasons & (byte)(1 << (int)now.season)) == 0 && (crop.fruitSeasons & (byte)(1 << (int)soon.season)) != 0)
								p.blightDay = d;
						}
					}
					// Drought: kills a crop, or a perennial still growing; a grown one just sets no fruit while it's dry.
					if (p.water <= 0 && !p.nearWater) {
						if (++p.dryDays >= kDryDaysToDie) {
							p.dryDays = kDryDaysToDie;
							if (!(crop.perennial && p.growth >= 1)) {
								p.dead = true;
								continue;
							}
						}
					} else {
						p.dryDays = 0;
					}
					float mean = dailyMeanAt(mid, d);
					if (p.growth >= 1) {
						if (!crop.perennial) {
							if (++p.ripeDays > kRotDays) p.dead = true;
							continue;
						}
						if (p.fruit) {
							if (++p.ripeDays > kRotDays) {  // unpicked: the fruit drops
								p.fruit = false;
								p.ripeDays = 0;
							}
							continue;
						}
						// Fruit set: in one of its seasons (any, in the tropics), once a season, on a wet day that's warm
						// enough; apples only after a freezing night since the last crop, peaches not after a late frost.
						Calendar cal = calendarAt((d + 0.5) * daySeconds(), daySeconds(), info_.seasonDays);
						bool inSeason = tropic || (crop.fruitSeasons & (byte)(1 << (int)cal.season)) != 0;
						bool rested = p.fruitedDay < 0 || d - p.fruitedDay >= cal.seasonDays;
						bool blighted = p.blightDay >= 0 && d < p.blightDay + kBlossomDays + cal.seasonDays;
						bool wet = p.water > 0 || p.nearWater;
						if (inSeason && rested && !blighted && wet && mean >= crop.tempMin && mean <= crop.tempMax && (!crop.chill || p.chilled)) {
							p.fruit = true;
							p.ripeDays = 0;
							p.fruitedDay = d;
							p.chilled = false;
						}
						continue;
					}
					// A day's growth: wet, and the day's mean in the crop's range.
					if (p.water > 0 && mean >= crop.tempMin && mean <= crop.tempMax) {
						float step = (1.0f / (float)G.max(1, crop.days)) * (1.0f + kFarmingGrowth * skillFraction(Skill.Farming));
						if (p.fertility < 30) step *= 0.5f;
						p.growth = G.min(1.0f, p.growth + step);
					}
				}
				if ((p.water > 0) != wasWet) setPlotCells(p);
				habitat_.forgetChunk(world.chunkKey(floorDiv(p.cell.x, world.kChunkCells), floorDiv(p.cell.z, world.kChunkCells)));
			}
		}
	}
}

file static class FarmL {
	public const double kCellM = world.kCellM;

	public static readonly string[] kSkillIds = { "mining", "farming", "husbandry", "crafting", "survival" };
	public static readonly string[] kSkillNames = { "Mining", "Farming", "Husbandry", "Crafting", "Survival" };
	public static readonly string[] kSkillBlurbs = {
		"Rises with every stud you dig. Digs quicker.",
		"Rises from tilling, sowing and reaping. Crops grow a little quicker, yield more and take less from the earth.",
		"Rises from feeding and taming animals. Animals take fewer feeds to tame.",
		"Rises with every batch made by hand or at a workstation. Everything is made quicker.",
		"Rises from gathering, hunting and butchering. More from wild plants; drying and salting go quicker in the sun.",
	};

	// std::tolower on each byte, in the "C" locale: only A..Z change.
	public static string lowerName(string s) {
		char[] a = s.ToCharArray();
		for (int i = 0; i < a.Length; ++i)
			if (a[i] >= 'A' && a[i] <= 'Z') a[i] = (char)(a[i] + ('a' - 'A'));
		return new string(a);
	}

	public static string fmtSecs(float s) => sprintf(s < 10 ? "%.1f s" : "%.0f s", (double)s);

	// What a plot starts with when this is turned.
	public static float fertilityOf(world.Mat m) {
		switch (m) {
			case world.Mat.Grass: return 70;
			case world.Mat.ForestGrass: return 80;
			case world.Mat.JungleGrass: return 75;
			case world.Mat.DryGrass: return 50;
			case world.Mat.Moss: return 40;
			case world.Mat.Dirt: return 60;
			case world.Mat.Mud: return 70;
			default: return -1;  // can't be tilled
		}
	}

	public const ulong kCropIdMark = 0x4000000040000000ul;

	// "an apple tree", "a grape vine", "strawberries".
	public static string withArticle(string lower) {
		if (empty(lower)) return lower;
		if (lower[lower.Length - 1] == 's') return lower;
		char c = lower[0];
		return (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' ? "an " : "a ") + lower;
	}

	// "in autumn", "in winter and spring", "all year".
	public static string seasonList(byte mask) {
		if ((mask & 15) == 15) return "all year";
		var names = new List<string>();
		for (int i = 0; i < 4; ++i)
			if ((mask & (1 << i)) != 0) names.Add(kNames[i]);
		if (names.Count == 0) return "never";
		string s = "in ";
		for (int i = 0; i < names.Count; ++i) {
			if (i > 0) s += i + 1 == names.Count ? " and " : ", ";
			s += names[i];
		}
		return s;
	}
	static readonly string[] kNames = { "spring", "summer", "autumn", "winter" };

	// The plots a sickle takes with the one aimed at: the eight round it, with ripe or dead grain, at about its height.
	public static bool sickleTakes(survival.Plot aimed, survival.Plot other, List<survival.CropDef> crops) {
		if (ReferenceEquals(aimed, other) || other.bare() || (!other.ripe() && !other.dead)) return false;
		if (crops[other.crop].kind != "grain") return false;
		return llabs(other.cell.x - aimed.cell.x) <= survival.SurvivalWorld.kPlotSpan && llabs(other.cell.z - aimed.cell.z) <= survival.SurvivalWorld.kPlotSpan &&
		       llabs(other.cell.y - aimed.cell.y) <= 3;
	}
}
