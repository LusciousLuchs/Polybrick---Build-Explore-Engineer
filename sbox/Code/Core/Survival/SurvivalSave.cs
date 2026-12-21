// src/survival/SurvivalSave.cpp. Saving and loading survival worlds. A world is a folder:
//   world.json    settings, time, the player, workstations, harvested features, animals killed (by region)
//   terrain.json  dug and placed terrain cells
//   build.pbb     the player's constructions (a blueprint)
//   vessels/      each vessel's parts, v<id>.pbb (in its own lattice; world.json says where it is)
// Files are written to a temporary name and renamed, so a crash mid-save leaves the last good save. Files go through
// G.files (the host's file system).
using Life = PolyBrick.life;

namespace PolyBrick;

public static partial class survival {
	public sealed partial class SurvivalWorld {
		public bool save(string dir, ref string errors) {
			if (!files.makeDirs(dir)) {
				errors += "can't create " + dir + "\n";
				return false;
			}

			var w = new json.Writer();
			w.beginObject()
			    .key("format").value("polybrick.world")
			    .key("version").value(kWorldFormatVersion)
			    .key("name").value(info_.name)
			    .key("created").value(info_.created)
			    .key("game").value(info_.game)
			    .newline().key("generator");
			SaveL.writeSettings(w, info_.gen);
			w.key("difficulty").value(difficultyId(info_.difficulty))
			    .key("dayMinutes").value((double)info_.dayMinutes)
			    .key("seasonDays").value(info_.seasonDays)
			    .key("spoilage").value(spoilageId(info_.spoilage))
			    .key("time").value(time_)
			    .key("rolls").value(toStr(rolls_))
			    .newline().key("player").beginObject();
			w.key("pos");
			SaveL.writeVec(w, player_.pos);
			w.key("spawn");
			SaveL.writeVec(w, player_.spawn);
			w.key("yaw").value((double)player_.yaw).key("pitch").value((double)player_.pitch)
			    .key("hotbar").value(player_.hotbar)
			    .key("needs").beginObject()
			    .key("health").value((double)player_.needs.health)
			    .key("hunger").value((double)player_.needs.hunger)
			    .key("thirst").value((double)player_.needs.thirst)
			    .key("stamina").value((double)player_.needs.stamina)
			    .key("warmth").value((double)player_.needs.warmth);
			w.key("diet").beginObject();
			for (int i = 0; i < kNutrients; ++i) w.key(nutrientId((Nutrient)i)).value((double)player_.needs.diet[i]);
			w.endObject().endObject();
			w.key("fatigue").beginObject();
			foreach (var kv in player_.fatigue) w.key(kv.Key).value((double)kv.Value);
			w.endObject();
			// Spent arrows, darts and javelins lying whole, to be picked up.
			w.key("spent").beginArray();
			foreach (Projectile pr in projectiles_)
				if (pr.landed && pr.keep)
					w.beginArray().value(rules_.item(pr.ammo).id).value(pr.pos.x).value(pr.pos.y).value(pr.pos.z)
					    .value(pr.vel.x).value(pr.vel.y).value(pr.vel.z).value((double)pr.age).endArray();
			w.endArray();
			// What you wear: shield, helmet, body armour.
			w.key("worn").beginArray();
			foreach (ItemStack s in player_.worn) {
				if (s.empty()) w.raw("null");
				else w.beginArray().value(rules_.item(s.item).id).value((double)s.durability).endArray();
			}
			w.endArray()
			    .key("dead").value(player_.dead);
			if (player_.sick > 0) w.key("sick").value((double)player_.sick).key("retch").value((double)player_.retch);
			if (player_.tipsy > 0) w.key("tipsy").value((double)player_.tipsy);
			w.key("skills").beginObject();
			for (int i = 0; i < kSkills; ++i) w.key(skillId((Skill)i)).value((double)player_.skills[i]);
			w.endObject();
			w.newline().key("slots").beginArray();
			foreach (ItemStack s in player_.inv.slots) SaveL.writeStack(w, rules_, s);
			w.endArray().newline().key("parts").beginArray();
			foreach (var kv in player_.inv.parts)
				w.beginArray().value(rules_.parts().part(kv.Key.first).id).value(rules_.parts().material(kv.Key.second).id).value(kv.Value).endArray();
			w.endArray().key("handQueue");
			SaveL.writeJobs(w, rules_, player_.handQueue);
			w.key("handOutput");
			SaveL.writeTray(w, rules_, player_.handOutput);
			w.endObject();

			w.newline().key("stations").beginArray();
			foreach (Station s in stations_) {
				w.newline().beginObject()
				    .key("id").value((long)s.id)
				    .key("station").value(rules_.station(s.def).id);
				if (s.vessel != 0) w.key("vessel").value((long)s.vessel);
				w
				    .key("cell").beginArray().value(s.cell.x).value(s.cell.y).value(s.cell.z).endArray()
				    .key("rot").value(s.rot)
				    .key("fuel").value((double)s.fuel)
				    .key("lit").value(s.lit)
				    .key("queue");
				SaveL.writeJobs(w, rules_, s.queue);
				w.key("output");
				SaveL.writeTray(w, rules_, s.output);
				if (s.items.Length != 0) {
					w.key("updated").value(s.updated).key("items").beginArray();
					foreach (ItemStack it in s.items) SaveL.writeStack(w, rules_, it);
					w.endArray();
				}
				w.endObject();
			}
			w.endArray().key("nextStation").value((long)nextStation_);

			w.newline().key("vessels").beginArray();
			foreach (Vessel v in vessels_) {
				w.newline().beginObject().key("id").value((long)v.id).key("pos");
				SaveL.writeVec(w, v.pos);
				w.key("rot").beginArray().value(v.rot.w).value(v.rot.x).value(v.rot.y).value(v.rot.z).endArray().key("vel");
				SaveL.writeVec(w, v.vel);
				w.key("spin");
				SaveL.writeVec(w, v.spin);
				w.key("sails").value(v.helm.sails).key("anchored").value(v.anchored);
				if (v.anchored) {
					w.key("anchorAt");
					SaveL.writeVec(w, v.anchorAt);
				}
				if (v.fill().Count != 0) {
					w.key("fill").beginArray();
					foreach (float f in v.fill()) w.value(G.round((double)f * 1000) / 1000);
					w.endArray();
				}
				w.endObject();
			}
			w.endArray().key("nextVessel").value((long)nextVessel_);

			w.newline().key("harvested").beginArray();
			foreach (var kv in harvested_.items()) w.beginArray().value(toStr(kv.Key)).value(kv.Value).endArray();
			w.endArray();
			// Tilled plots and what grows on them.
			w.newline().key("plots").beginArray();
			foreach (var kv in plots_.items()) {
				Plot p = kv.Value;
				w.newline().beginObject().key("cell").beginArray().value(p.cell.x).value(p.cell.y).value(p.cell.z).endArray();
				if (!p.bare()) w.key("crop").value(rules_.crop(p.crop).id);
				w.key("growth").value((double)p.growth).key("water").value((double)p.water).key("dryDays").value(p.dryDays)
				    .key("fertility").value((double)p.fertility).key("ripeDays").value(p.ripeDays).key("dead").value(p.dead)
				    .key("nearWater").value(p.nearWater).key("day").value(p.day);
				if (p.perennial)
					w.key("fruit").value(p.fruit).key("fruitedDay").value(p.fruitedDay).key("chilled").value(p.chilled).key("blightDay").value(p.blightDay);
				w.endObject();
			}
			w.endArray();
			if (life_ != null) {
				w.newline().key("life");
				life_.write(w);
			}
			w.endObject();
			bool ok = SaveL.writeFile(dir + "/world.json", w.text() + "\n", ref errors);

			// Terrain edits, as flat [x, y, z, material] runs against a table of material ids.
			var t = new json.Writer();
			t.beginObject().key("format").value("polybrick.terrain").key("version").value(1).key("materials").beginArray();
			for (int m = 0; m < world.kMatCount; ++m) t.value(world.matInfo((world.Mat)m).id);
			t.endArray().newline().key("cells").beginArray();
			// Ordered, so the same world saves to the same bytes.
			var cells = new List<(world.CellPos c, world.Mat m)>();
			foreach (var ce in terrain_.edits())
				foreach (var km in ce.Value) cells.Add((world.cellFromKey(ce.Key, km.Key), km.Value));
			G.sort(cells, (a, b) => a.c.x != b.c.x ? a.c.x < b.c.x : a.c.z != b.c.z ? a.c.z < b.c.z : a.c.y < b.c.y);
			int n = 0;
			foreach (var (c, m) in cells) {
				if (n++ % 8 == 0) t.newline();
				t.value(c.x).value(c.y).value(c.z).value((int)m);
			}
			t.endArray().endObject();
			ok = SaveL.writeFile(dir + "/terrain.json", t.text() + "\n", ref errors) && ok;

			var meta = new BlueprintMeta();
			meta.name = info_.name;
			meta.description = "Constructions in a survival world";
			meta.created = info_.created;
			Blueprint bp = blueprintFromScene(scene_, null, meta);
			bp.game = empty(info_.game) ? bp.game : info_.game;
			ok = SaveL.writeFile(dir + "/build.pbb", writeBlueprint(bp, rules_.parts()), ref errors) && ok;

			// Each vessel's parts, and none left over from vessels that are gone.
			string vdir = dir + "/vessels";
			files.makeDirs(vdir);
			var keep = new List<string>();
			foreach (Vessel v in vessels_) {
				var vm = new BlueprintMeta();
				vm.name = info_.name + " vessel " + toStr((long)v.id);
				vm.description = "A vessel in a survival world";
				vm.created = info_.created;
				Blueprint vb = blueprintFromScene(v.scene(), null, vm);
				vb.game = bp.game;
				keep.Add("v" + toStr((long)v.id) + ".pbb");
				ok = SaveL.writeFile(vdir + "/" + back(keep), writeBlueprint(vb, rules_.parts()), ref errors) && ok;
			}
			foreach (string name in files.list(vdir, "")) {
				if (name.Length > 5 && name[0] == 'v' && name.EndsWith(".pbb", StringComparison.Ordinal) && !keep.Contains(name))
					files.remove(vdir + "/" + name);
			}
			return ok;
		}

		public static bool readInfo(string dir, ref WorldInfo @out, ref string errors) {
			double time = 0;
			return readInfo(dir, ref @out, ref time, ref errors);
		}

		public static bool readInfo(string dir, ref WorldInfo @out, ref double time, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(dir + "/world.json", ref errors)) return false;
			json.Value r = doc.root();
			if (r.str("format") != "polybrick.world") {
				errors += dir + "/world.json: not a PolyBrick world\n";
				return false;
			}
			if (r.integer("version", 0) > kWorldFormatVersion) {
				errors += dir + "/world.json: saved by a newer version of PolyBrick\n";
				return false;
			}
			@out.name = r.str("name", "World");
			@out.created = r.str("created");
			@out.game = r.str("game");
			@out.gen = SaveL.readSettings(r.get("generator"));
			if (!difficultyFromId(r.str("difficulty", "normal"), ref @out.difficulty)) @out.difficulty = Difficulty.Normal;
			@out.dayMinutes = (float)r.number("dayMinutes", 24);
			@out.seasonDays = clampSeasonDays((int)r.integer("seasonDays", kDefaultSeasonDays));
			// Worlds from before 0.13.0 get the default for their difficulty.
			if (!spoilageFromId(r.str("spoilage"), ref @out.spoilage)) @out.spoilage = defaultSpoilage(@out.difficulty);
			time = r.number("time", 0);
			return true;
		}

		public bool load(string dir, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(dir + "/world.json", ref errors)) return false;
			json.Value r = doc.root();
			if (r.str("format") != "polybrick.world" || r.integer("version", 0) > kWorldFormatVersion) {
				errors += dir + "/world.json: not a world this version can read\n";
				return false;
			}
			// The generator settings must be the ones this world was made with (the constructor took them from readInfo).
			time_ = r.number("time", 0);
			rolls_ = G.strtoull(r.str("rolls", "0"));

			json.Value p = r.get("player");
			player_.assign(new Player());
			player_.inv.setRules(rules_);
			player_.pos = SaveL.readVec(p.get("pos"));
			player_.spawn = SaveL.readVec(p.get("spawn"), player_.pos);
			player_.yaw = (float)p.number("yaw", 0);
			player_.pitch = (float)p.number("pitch", 0);
			player_.hotbar = (int)G.clamp(p.integer("hotbar", 0), 0L, (long)(Inventory.kHotbar - 1));
			json.Value nd = p.get("needs");
			player_.needs.health = (float)nd.number("health", 100);
			player_.needs.hunger = (float)nd.number("hunger", 100);
			player_.needs.thirst = (float)nd.number("thirst", 100);
			player_.needs.stamina = (float)nd.number("stamina", 100);
			player_.needs.warmth = (float)nd.number("warmth", 100);
			// Worlds from before 0.8.0 have no diet: start it comfortably fed.
			json.Value diet = nd.get("diet");
			for (int i = 0; i < kNutrients; ++i)
				player_.needs.diet[i] = G.clamp((float)diet.number(nutrientId((Nutrient)i), 70), 0.0f, 100.0f);
			json.Value fat = p.get("fatigue");
			foreach (string k in fat.keys()) player_.fatigue[k] = G.max(0.0f, (float)fat.number(k, 0));
			player_.dead = p.get("dead").asBool(false);
			player_.sick = G.max(0.0f, (float)p.number("sick", 0));
			player_.retch = (float)p.number("retch", 0);
			player_.tipsy = G.clamp((float)p.number("tipsy", 0), 0.0f, 100.0f);
			player_.skills = new float[kSkills];
			json.Value sk = p.get("skills");
			for (int i = 0; i < kSkills; ++i) player_.skills[i] = G.max(0.0f, (float)sk.number(skillId((Skill)i), 0));
			player_.worn = arrayOf(kWornSlots, () => new ItemStack());
			player_.blocking = false;
			{
				int k = 0;
				foreach (json.Value s in p.get("worn").items()) {
					if (k >= player_.worn.Length) break;
					if (s.isArray() && s.size() >= 2) {
						ItemIndex it = rules_.findItem(s.at(0).asString());
						// Only into the slot it belongs in (a renamed or changed item is dropped).
						if (it != kNoItem && rules_.item(it).wearable() && (int)rules_.item(it).wornSlot() == k)
							player_.worn[k] = new ItemStack(it, 1, (float)s.at(1).asNumber(), 1);
					}
					++k;
				}
			}
			projectiles_.Clear();
			foreach (json.Value a in p.get("spent").items()) {
				if (!a.isArray() || a.size() < 8) continue;
				var pr = new Projectile();
				pr.ammo = rules_.findItem(a.at(0).asString());
				if (pr.ammo == kNoItem) continue;
				pr.id = nextProjectile_++;
				pr.pos = new DVec3(a.at(1).asNumber(), a.at(2).asNumber(), a.at(3).asNumber());
				pr.vel = new DVec3(a.at(4).asNumber(), a.at(5).asNumber(), a.at(6).asNumber());
				pr.age = (float)a.at(7).asNumber();
				pr.landed = pr.keep = true;
				projectiles_.Add(pr);
			}
			string warnings = "";
			{
				int i = 0;
				foreach (json.Value s in p.get("slots").items()) {
					if (i >= player_.inv.slots.Length) break;
					SaveL.readStack(s, rules_, ref player_.inv.slots[i], ref warnings);
					++i;
				}
			}
			foreach (json.Value e in p.get("parts").items()) {
				PartIndex pi = rules_.parts().findPart(e.at(0).asString());
				MaterialIndex m = rules_.parts().findMaterial(e.at(1).asString());
				if (pi != kNoPart && m != kNone16) player_.inv.addPart(pi, m, (int)e.at(2).asInt());
			}
			SaveL.readJobs(p.get("handQueue"), rules_, player_.handQueue, ref warnings);
			SaveL.readTray(p.get("handOutput"), rules_, player_.handOutput);

			stations_.Clear();
			foreach (json.Value s in r.get("stations").items()) {
				var st = new Station();
				st.id = (uint)s.integer("id", 0);
				st.vessel = (uint)s.integer("vessel", 0);
				st.def = rules_.findStation(s.str("station"));
				if (st.def == kHand || st.id == 0) {
					warnings += "unknown workstation " + s.str("station") + " was dropped\n";
					continue;
				}
				json.Value c = s.get("cell");
				st.cell = new world.CellPos(c.at(0).asInt(), c.at(1).asInt(), c.at(2).asInt());
				st.rot = (int)s.integer("rot", 0) & 3;
				st.fuel = (float)s.number("fuel", 0);
				st.lit = s.get("lit").asBool(false) && st.fuel > 0;
				SaveL.readJobs(s.get("queue"), rules_, st.queue, ref warnings);
				SaveL.readTray(s.get("output"), rules_, st.output);
				// A container's slots (more than its data now has are tipped into what's left, or lost).
				st.items = arrayOf(rules_.station(st.def).slots, () => new ItemStack());
				st.updated = s.number("updated", time_);
				int k = 0;
				foreach (json.Value it in s.get("items").items()) {
					var stack = new ItemStack();
					bool ok = SaveL.readStack(it, rules_, ref stack, ref warnings);
					if (k < st.items.Length) st.items[k] = stack;
					else if (ok && addToStacks(st.items, rules_, stack.item, stack.count, stack.durability, stack.fresh) > 0)
						warnings += "a container had more than fits in it now; the rest was lost\n";
					++k;
				}
				stations_.Add(st);
			}
			nextStation_ = (uint)r.integer("nextStation", 1);
			foreach (Station s in stations_) nextStation_ = G.max(nextStation_, s.id + 1);

			harvested_.Clear();
			foreach (json.Value h in r.get("harvested").items())
				harvested_[G.strtoull(h.at(0).asString())] = h.at(1).asNumber();
			plots_.Clear();
			foreach (json.Value pv in r.get("plots").items()) {
				json.Value c = pv.get("cell");
				if (!c.isArray() || c.size() < 3) continue;
				var pl = new Plot();
				pl.cell = new world.CellPos(c.at(0).asInt(), c.at(1).asInt(), c.at(2).asInt());
				pl.cell.x = floorDiv(pl.cell.x, kPlotSpan) * kPlotSpan;
				pl.cell.z = floorDiv(pl.cell.z, kPlotSpan) * kPlotSpan;
				string cropId = pv.str("crop", "");
				pl.crop = empty(cropId) ? kNoCrop : rules_.findCrop(cropId);
				if (!empty(cropId) && pl.crop == kNoCrop) warnings += "plot: unknown crop " + cropId + " dropped\n";
				pl.growth = G.clamp((float)pv.number("growth", 0), 0.0f, 1.0f);
				pl.water = G.max(0.0f, (float)pv.number("water", 0));
				pl.dryDays = (int)pv.integer("dryDays", 0);
				pl.fertility = G.clamp((float)pv.number("fertility", 60), 0.0f, 100.0f);
				pl.ripeDays = (int)pv.integer("ripeDays", 0);
				pl.dead = pv.get("dead").asBool(false);
				pl.nearWater = pv.get("nearWater").asBool(false);
				pl.day = (int)pv.integer("day", 0);
				pl.perennial = pl.crop != kNoCrop && rules_.crop(pl.crop).perennial;
				if (pl.perennial) {
					pl.fruit = pv.get("fruit").asBool(false);
					pl.fruitedDay = (int)pv.integer("fruitedDay", -1);
					pl.chilled = pv.get("chilled").asBool(true);
					pl.blightDay = (int)pv.integer("blightDay", -1);
				}
				plots_[plotKey(pl.cell.x, pl.cell.z)] = pl;
			}
			if (life_ != null) {
				life_.clear();
				life_.read(r.get("life"), ref warnings);
			}

			// Terrain (with the day's ice first, so the holes cut in it come back).
			terrain_.setIceYear(snowYear());
			terrain_.clearEdits();
			var td = new json.Document();
			string terr = "";
			if (td.loadFile(dir + "/terrain.json", ref terr)) {
				json.Value tr = td.root();
				var table = new List<world.Mat>();
				foreach (json.Value m in tr.get("materials").items()) {
					world.Mat mm = world.Mat.Stone;
					if (!world.matFromId(m.asString(), ref mm)) warnings += "unknown terrain material\n";
					table.Add(mm);
				}
				json.Value cells = tr.get("cells");
				for (int k = 0; k + 3 < cells.size(); k += 4) {
					long m = cells.at(k + 3).asInt();
					if (m < 0 || m >= table.Count) continue;
					terrain_.setCell(cells.at(k).asInt(), cells.at(k + 1).asInt(), cells.at(k + 2).asInt(), table[(int)m]);
				}
			} else if (files.exists(dir + "/terrain.json")) {
				errors += terr;
				return false;
			}

			// Constructions: added in id order without the "must connect" rule, so every saved part comes back as it was.
			scene_.clear();
			if (files.exists(dir + "/build.pbb")) {
				var bp = new Blueprint();
				if (!loadBlueprintFile(dir + "/build.pbb", rules_.parts(), ref bp, ref errors)) return false;
				G.sort(bp.parts, (a, b) => a.id < b.id);
				var opt = new PlacementOptions();
				opt.requireConnection = false;
				PartId maxId = 0;
				foreach (PartInstance part in bp.parts) {
					string why = "";
					if (!scene_.addPart(part, opt, ref why)) warnings += "a saved part could not be restored: " + why + "\n";
					maxId = G.max(maxId, part.id);
				}
				scene_.setNextId(G.max(scene_.nextId(), maxId + 1));
				if (bp.missing.Count != 0) warnings += toStr(bp.missing.Count) + " parts from missing data packs were dropped\n";
				scene_.takeEvents();
			}

			// Vessels: their parts, then where they are and how they lie, then the stations aboard.
			vessels_.Clear();
			helm_ = aboard_ = 0;
			nextVessel_ = (uint)r.integer("nextVessel", 1);
			foreach (json.Value e in r.get("vessels").items()) {
				var v = new Vessel(rules_.parts());
				v.id = (uint)e.integer("id", 0);
				if (v.id == 0) continue;
				nextVessel_ = G.max(nextVessel_, v.id + 1);
				var vb = new Blueprint();
				string verr = "";
				if (!loadBlueprintFile(dir + "/vessels/v" + toStr((long)v.id) + ".pbb", rules_.parts(), ref vb, ref verr)) {
					warnings += "a vessel's parts could not be read: " + verr;
					continue;
				}
				G.sort(vb.parts, (a, b) => a.id < b.id);
				var opt = new PlacementOptions();
				opt.requireConnection = false;
				PartId maxId = 0;
				foreach (PartInstance part in vb.parts) {
					string why = "";
					if (!v.scene().addPart(part, opt, ref why)) warnings += "a vessel's part could not be restored: " + why + "\n";
					maxId = G.max(maxId, part.id);
				}
				v.scene().setNextId(G.max(v.scene().nextId(), maxId + 1));
				v.scene().takeEvents();
				v.pos = SaveL.readVec(e.get("pos"));
				json.Value q = e.get("rot");
				v.rot = quatNormalize(new Quat(q.at(0).asNumber(1), q.at(1).asNumber(), q.at(2).asNumber(), q.at(3).asNumber()));
				v.vel = SaveL.readVec(e.get("vel"));
				v.spin = SaveL.readVec(e.get("spin"));
				v.helm.sails = e.get("sails").asBool(false);
				v.anchored = e.get("anchored").asBool(false);
				if (v.anchored) v.anchorAt = SaveL.readVec(e.get("anchorAt"));
				var fill = new List<float>();
				foreach (json.Value f in e.get("fill").items()) fill.Add((float)f.asNumber());
				refreshVessel(v);
				v.setFill(fill);
				vessels_.Add(v);
			}
			// Stations aboard a vessel that's gone are dropped.
			stations_.RemoveAll(s => {
				if (s.vessel == 0 || vessel(s.vessel) != null) return false;
				warnings += "a workstation aboard a lost vessel was dropped\n";
				return true;
			});
			if (!empty(warnings)) errors += warnings;  // not fatal: the world loaded
			return true;
		}
	}
}

file static class SaveL {
	public static bool writeFile(string path, string text, ref string errors) {
		string tmp = path + ".tmp";
		if (!files.write(tmp, text)) {
			errors += "can't write " + path + "\n";
			return false;
		}
		if (!files.rename(tmp, path)) {
			files.remove(path);
			if (!files.rename(tmp, path)) {
				errors += "can't replace " + path + "\n";
				return false;
			}
		}
		return true;
	}

	public static void writeVec(json.Writer w, DVec3 v) {
		w.beginArray().value(v.x).value(v.y).value(v.z).endArray();
	}

	public static DVec3 readVec(json.Value v) => readVec(v, new DVec3());
	public static DVec3 readVec(json.Value v, DVec3 def) {
		if (!v.isArray() || v.size() != 3) return def;
		return new DVec3(v.at(0).asNumber(), v.at(1).asNumber(), v.at(2).asNumber());
	}

	public static void writeJobs(json.Writer w, survival.Rules rules, List<survival.Job> q) {
		w.beginArray();
		foreach (survival.Job j in q) {
			w.beginObject().key("process").value(rules.process(j.process).id).key("batches").value(j.batches)
			    .key("progress").value((double)j.progress);
			if (j.fresh < 1) w.key("fresh").value((double)j.fresh);
			w.endObject();
		}
		w.endArray();
	}

	// A stack: [id, count, durability] and, for food that isn't perfectly fresh, its freshness.
	public static void writeStack(json.Writer w, survival.Rules rules, survival.ItemStack s) {
		if (s.empty()) {
			w.raw("null");
			return;
		}
		w.beginArray().value(rules.item(s.item).id).value(s.count).value((double)s.durability);
		if (s.fresh < 1) w.value((double)s.fresh);
		w.endArray();
	}

	// Stacks saved before 0.13.0 have no freshness: they load fresh.
	public static bool readStack(json.Value v, survival.Rules rules, ref survival.ItemStack @out, ref string warnings) {
		@out = new survival.ItemStack();
		if (!v.isArray() || v.size() < 2) return false;
		ItemIndex it = rules.findItem(v.at(0).asString());
		if (it == survival.kNoItem) {
			warnings += "unknown item " + v.at(0).asString() + " was dropped\n";
			return false;
		}
		@out = new survival.ItemStack(it, (int)v.at(1).asInt(1), v.size() > 2 ? (float)v.at(2).asNumber(0) : 0.0f,
		                              v.size() > 3 ? clamp((float)v.at(3).asNumber(1), 0.0f, 1.0f) : 1.0f);
		return true;
	}

	public static void readJobs(json.Value v, survival.Rules rules, List<survival.Job> q, ref string warnings) {
		foreach (json.Value j in v.items()) {
			ProcessIndex p = rules.findProcess(j.str("process"));
			if (p >= rules.processes().Count) {
				warnings += "a queued job for unknown process " + j.str("process") + " was dropped\n";
				continue;
			}
			q.Add(new survival.Job {
				process = p, batches = (int)max(1L, j.integer("batches", 1)), progress = (float)j.number("progress", 0),
				fresh = clamp((float)j.number("fresh", 1), 0.0f, 1.0f)
			});
		}
	}

	public static void writeTray(json.Writer w, survival.Rules rules, survival.Tray t) {
		w.beginObject().key("items").beginArray();
		foreach (var kv in t.items) {
			w.beginArray().value(rules.item(kv.Key).id).value(kv.Value);
			if (t.freshOf(kv.Key) < 1) w.value((double)t.freshOf(kv.Key));
			w.endArray();
		}
		w.endArray().key("parts").beginArray();
		foreach (var kv in t.parts)
			w.beginArray().value(rules.parts().part(kv.Key.first).id).value(rules.parts().material(kv.Key.second).id).value(kv.Value).endArray();
		w.endArray().endObject();
	}

	public static void readTray(json.Value v, survival.Rules rules, survival.Tray t) {
		foreach (json.Value e in v.get("items").items()) {
			ItemIndex i = rules.findItem(e.at(0).asString());
			if (i != survival.kNoItem) t.add(i, (int)e.at(1).asInt(), e.size() > 2 ? (float)e.at(2).asNumber(1) : 1.0f);
		}
		foreach (json.Value e in v.get("parts").items()) {
			PartIndex p = rules.parts().findPart(e.at(0).asString());
			MaterialIndex m = rules.parts().findMaterial(e.at(1).asString());
			if (p != kNoPart && m != kNone16) {
				var k = new survival.PartKey(p, m);
				t.parts.TryGetValue(k, out int n);
				t.parts[k] = n + (int)e.at(2).asInt();
			}
		}
	}

	public static void writeSettings(json.Writer w, world.WorldSettings g) {
		w.beginObject()
		    .key("seed").value(toStr(g.seed))
		    .key("sizeKm").value(g.sizeKm)
		    .key("resourceAbundance").value((double)g.resourceAbundance)
		    .key("vegetation").value((double)g.vegetation)
		    .key("mountains").value((double)g.mountains)
		    .key("hills").value((double)g.hills)
		    .key("landAmount").value((double)g.landAmount)
		    .key("generatorVersion").value(g.generatorVersion)
		    .endObject();
	}

	public static world.WorldSettings readSettings(json.Value v) {
		var g = new world.WorldSettings();
		g.seed = strtoull(v.str("seed", "1"));
		g.sizeKm = (int)v.integer("sizeKm", 4);
		g.resourceAbundance = (float)v.number("resourceAbundance", 1);
		g.vegetation = (float)v.number("vegetation", 1);
		g.mountains = (float)v.number("mountains", 1);
		g.hills = (float)v.number("hills", 1);
		g.landAmount = (float)v.number("landAmount", 0.5);
		g.generatorVersion = (int)v.integer("generatorVersion", 1);  // worlds from before it was saved
		return g;
	}
}
