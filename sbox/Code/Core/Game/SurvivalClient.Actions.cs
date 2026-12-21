// src/game/SurvivalGame.cpp: working, using and building (updateActions), and the helpers that go with them.
using static PolyBrick.survival;
using World = PolyBrick.world;

namespace PolyBrick;

public sealed partial class SurvivalClient {
	// ---- Building ----

	public void selectPart(PartIndex p, MaterialIndex m) {
		buildPart_ = p;
		buildMaterial_ = m;
		held_ = new HeldGroup();
		if (p == kNoPart) return;
		var pi = new PartInstance();
		pi.def = p;
		pi.material = m;
		held_.parts.Add(pi);
		held_.normalize(rules_.parts());
	}

	public bool stationGhost(ref world.CellPos cell) {
		Player pl = world_.player();
		ItemStack s = pl.inv.slots[pl.hotbar];
		if (s.empty() || rules_.item(s.item).placesStation == kHand) return false;
		if (target_.kind != TargetKind.Terrain || target_.face != Dir.PosY) return false;
		world.CellPos lo = new world.CellPos(), hi = new world.CellPos();
		world_.stationBox(rules_.item(s.item).placesStation, new world.CellPos(0, 0, 0), stationRot_, ref lo, ref hi);
		// Centre the footprint on the aimed cell, standing on its top.
		cell = new world.CellPos(target_.cell.x - hi.x / 2, target_.cell.y + 1, target_.cell.z - hi.z / 2);
		return true;
	}

	void updateActions(float dt) {
		Player pl = world_.player();
		bool input = !noInput_ && !paused_ && !showInventory_ && stationWindow_ == 0 && petWindow_ == 0 && !pl.dead &&
		             !pc_.bindingInProgress();
		targetText_ = "";
		targetWhy_ = "";
		targetHint_ = "";
		digArea_.Clear();
		targetColour_ = ClientL.IM_COL32(255, 255, 255, 235);

		// Hotbar.
		if (input) {
			for (int i = 0; i < Inventory.kHotbar; ++i)
				if (pc_.pressed((Act)((int)Act.Slot1 + i))) pl.hotbar = i;
			const int n = Inventory.kHotbar;
			if (pc_.pressed(Act.NextItem)) pl.hotbar = (pl.hotbar + 1) % n;
			if (pc_.pressed(Act.PrevItem)) pl.hotbar = (pl.hotbar + n - 1) % n;
			if (pc_.pressed(Act.BuildMode)) {
				buildMode_ = !buildMode_;
				if (buildMode_ && buildPart_ == kNoPart && pl.inv.parts.Count != 0) {
					PartKey first = pl.inv.parts.Keys.First();
					selectPart(first.first, first.second);
				}
				say(buildMode_ ? "Building: " + pc_.keys(Act.PlacePart) + " places, " + pc_.keys(Act.TurnPart) + " turns, " +
				                     pc_.keys(Act.TipPart) + " tips, " + pc_.keys(Act.Inventory) + " picks a part"
				               : "Building off");
			}
			if (buildMode_ && !held_.empty()) {
				if (pc_.pressed(Act.TurnPart)) held_.turn(Orientation.yaw(1));
				if (pc_.pressed(Act.TurnPartBack)) held_.turn(Orientation.yaw(3));
				if (pc_.pressed(Act.TipPart)) held_.turn(Orientation.about(Axis.X, 1));
				if (pc_.pressed(Act.TipPartSide)) held_.turn(Orientation.about(Axis.Z, 1));
			}
			if (pc_.pressed(Act.TurnStation)) stationRot_ = (stationRot_ + 1) & 3;
		}

		// Describe what's aimed at.
		float seconds = 0;
		Result can = new Result();
		string key = "";
		switch (target_.kind) {
			case TargetKind.Feature: {
				world.FeatureDef d = features_.def(target_.feature.def);
				can = world_.canHarvest(target_.feature.id, ref seconds);
				targetText_ = d.name;
				key = "f" + toStr(target_.feature.id);
				Plot plot = world_.plotOfFeature(target_.feature.id);
				if (plot != null) {
					targetText_ = world_.plotText(plot);
					ItemStack h = pl.inv.slots[pl.hotbar];
					if (!h.empty() && rules_.item(h.item).id == "pb:pot_of_water" && !plot.nearWater)
						targetHint_ = pc_.keys(Act.UseItem) + ": water it";
					else if (!h.empty() && rules_.item(h.item).id == "pb:compost" && plot.fertility < 99.5f)
						targetHint_ = pc_.keys(Act.UseItem) + ": feed the earth";
					else if (!plot.dead && !plot.ripe() && plot.water <= 0 && !plot.nearWater)
						targetHint_ = plot.perennial && plot.grown() ? "Dry: it sets no fruit until it's watered" : "Dry: water it with a pot of water";
					else if (plot.perennial && plot.grown() && !plot.fruit && pl.inv.bestTool("hoe") >= 0)
						targetHint_ = "A hoe grubs it up";
				}
				break;
			}
			case TargetKind.Terrain: {
				world.Mat m = world_.terrain().cell(target_.cell.x, target_.cell.y, target_.cell.z);
				targetText_ = World.matInfo(m).name;
				ItemStack h = pl.inv.slots[pl.hotbar];
				Plot plot = world_.plotAt(target_.cell);
				if (plot != null) targetText_ = world_.plotText(plot);
				string cellKey = toStr(target_.cell.x) + "," + toStr(target_.cell.y) + "," + toStr(target_.cell.z);
				// A hoe in hand over earth tills a plot; elsewhere a tool breaks a patch across the face (sneaking, one stud).
				tilling_ = !h.empty() && rules_.item(h.item).isTool && rules_.item(h.item).tool.kind == "hoe" && SurvivalWorld.tillable(m);
				if (tilling_) {
					can = world_.canTill(target_.cell, ref seconds);
					const int span = SurvivalWorld.kPlotSpan;
					long px = floorDiv(target_.cell.x, span) * span, pz = floorDiv(target_.cell.z, span) * span;
					digArea_.Add(target_.cell);
					for (int dx = 0; dx < span; ++dx)
						for (int dz = 0; dz < span; ++dz)
							if (px + dx != target_.cell.x || pz + dz != target_.cell.z) digArea_.Add(new world.CellPos(px + dx, target_.cell.y, pz + dz));
					key = "h" + cellKey;
					if (can.ok) targetHint_ = pc_.keys(Act.Work) + ": " + ClientL.lowerFirst(can.message);
				} else {
					bool one = walk_.sneaking;
					can = world_.canDig(target_.cell, target_.face, one, ref seconds, digArea_);
					if (digArea_.Count > 1) {
						targetText_ += "  (" + toStr(digArea_.Count) + " studs)";
						targetHint_ = pc_.keys(Act.Sneak) + ": dig a single stud";
					}
					key = "t" + cellKey + "/" + toStr((int)target_.face) + (one ? "s" : "");
				}
				if (plot != null) {
					string use = pc_.keys(Act.UseItem);
					CropIndex ci = h.empty() ? kNoCrop : rules_.cropForSeed(h.item);
					if (ci != kNoCrop && plot.bare()) targetHint_ = use + (rules_.crop(ci).perennial ? ": plant " : ": sow ") + ClientL.lowerFirst(rules_.crop(ci).name);
					else if (!h.empty() && rules_.item(h.item).id == "pb:pot_of_water" && !plot.nearWater) targetHint_ = use + ": water it";
					else if (!h.empty() && rules_.item(h.item).id == "pb:compost" && plot.fertility < 99.5f) targetHint_ = use + ": feed the earth";
					else if (plot.bare()) targetHint_ = "Hold seeds (or a sapling) and press " + use + " to sow; a pot of water wets it; compost feeds it";
				}
				break;
			}
			case TargetKind.Part: {
				PartInstance? found = world_.scene().find(target_.part);
				if (found != null) {
					PartInstance p = found.Value;
					targetText_ = rules_.parts().part(p.def).name + " (" + rules_.parts().material(p.material).name + ")";
					can = Result.yes();
					seconds = 0.4f;
					key = "p" + toStr(target_.part);
					// A rudder on a hull at the water's edge: launch it.
					if (rules_.parts().part(p.def).function.kind == "rudder") {
						Result l = world_.canLaunch(target_.part);
						if (l.ok) targetHint_ = pc_.keys(Act.Interact) + ": launch the boat";
						else if (!empty(l.message)) targetHint_ = "To launch: " + ClientL.lowerFirst(l.message);
					}
				}
				break;
			}
			case TargetKind.VesselPart: {
				Vessel v = world_.vessel(target_.vessel);
				PartInstance? found = v != null ? v.scene().find(target_.part) : null;
				if (found == null) break;
				PartInstance p = found.Value;
				targetText_ = rules_.parts().part(p.def).name + " (" + rules_.parts().material(p.material).name + ")";
				can = Result.yes();
				seconds = 0.4f;
				key = "v" + toStr(target_.vessel) + ":" + toStr(target_.part);
				string fn = rules_.parts().part(p.def).function.kind;
				string e = pc_.keys(Act.Interact);
				if (v.capsized()) targetHint_ = e + ": heave the boat upright";
				else if (fn == "rudder") targetHint_ = e + ": take the helm";
				else if (fn == "anchor") targetHint_ = e + (v.anchored ? ": raise the anchor" : ": drop the anchor");
				break;
			}
			case TargetKind.Station: {
				Station s = world_.station(target_.station);
				if (s != null) {
					targetText_ = rules_.station(s.def).name + "  [E] use";
					string why = "";
					if (!world_.stationWorking(s, ref why)) targetText_ += "  (" + why + ")";
				}
				break;
			}
			case TargetKind.Water: targetText_ = "Water  [E] drink"; break;
			case TargetKind.Spent:
				foreach (Projectile p in world_.projectiles())
					if (p.id == target_.spent)
						targetText_ = rules_.item(p.ammo).name + "  [" + pc_.keys(Act.Interact) + "] pick up";
				break;
			case TargetKind.Creature: {
				life.Creature c = world_.life().find(target_.creature);
				if (c != null) {
					life.SpeciesDef sd = world_.life().species().def(c.species);
					string kind = c.young ? "young " + ClientL.lowerFirst(sd.name) : ClientL.lowerFirst(sd.name);
					Result f = world_.canFeed(target_.creature);
					bool sexed = !empty(sd.milk.item) || !empty(sd.wool.item) || sd.has(life.kMatriarch);
					string sex = !sexed ? "" : c.female ? ", female" : ", male";
					if (c.tame) {
						targetText_ = c.name + " (your " + kind + sex + (c.stay ? ", staying)" : ", following)");
						if (c.eggs > 0) targetText_ += "  " + toStr(c.eggs) + (c.eggs == 1 ? " egg" : " eggs");
						if (c.shorn) targetText_ += ", shorn";
						targetColour_ = ClientL.IM_COL32(170, 225, 255, 245);
						targetHint_ = pc_.keys(Act.Interact) + (c.eggs > 0 ? ": its card (collect the eggs)" : ": its card");
						Result mk = world_.canMilk(target_.creature), sh = world_.canShear(target_.creature);
						if (f.ok) targetHint_ += "    " + pc_.keys(Act.UseItem) + ": feed it (heals)";
						else if (mk.ok) targetHint_ += "    " + pc_.keys(Act.UseItem) + ": milk her";
						else if (sh.ok) targetHint_ += "    " + pc_.keys(Act.UseItem) + ": shear it";
						else if (!empty(mk.message)) targetWhy_ = mk.message;
						else if (!empty(sh.message)) targetWhy_ = sh.message;
						if (c.health < c.maxHealth - 0.01f) targetHint_ += sprintf("    health %.0f%%", 100.0 * c.health / c.maxHealth);
					} else {
						targetText_ = (c.young ? "Young " + ClientL.lowerFirst(sd.name) : sd.name) + (sd.enemy() ? "  -  enemy" : "  -  neutral") + sex;
						if (c.perched) targetText_ += ", perched";
						else if (c.flying) targetText_ += ", on the wing";
						else if (c.swimming) targetText_ += ", afloat";
						if (sd.enemy()) targetColour_ = ClientL.IM_COL32(255, 150, 130, 245);
						if (sd.has(life.kSteal)) targetHint_ = "Steals the food out of your hand: put it away, or hold something else";
						else if (sd.has(life.kHiss)) targetHint_ = "Hisses, then beats you with its wings; it guards the nests about it";
						Result s = world_.canStrike(target_.creature, eye(), forward());
						ItemStack hs = pl.inv.slots[pl.hotbar];
						bool shooting = !hs.empty() && rules_.weapon(hs.item).ranged;
						if (!s.ok && !empty(s.message) && !shooting) targetWhy_ = s.message;
						if (sd.tameable()) {
							ItemStack h = pl.inv.slots[pl.hotbar];
							string lays = !empty(sd.lays)                                      ? " (tame, it lays an egg a day)"
							              : !empty(sd.milk.item) && !empty(sd.wool.item)     ? " (tame, it gives milk and wool)"
							              : !empty(sd.milk.item)                               ? " (tame, a female gives milk)"
							              : !empty(sd.wool.item)                               ? " (tame, it gives wool)"
							                                                                   : "";
							if (f.ok) {
								targetHint_ = pc_.keys(Act.UseItem) + ": feed it to tame it" + lays;
								if (c.fed > 0) targetHint_ += " (" + toStr(c.fed) + " of " + toStr(c.feedsNeeded) + ")";
							} else if (!h.empty() && sd.eats(rules_.item(h.item).id) && !empty(f.message)) {
								targetHint_ = f.message;
							} else {
								targetHint_ = "Tame it with " + foodList(sd) + (sd.enemy() ? ": crouch and come slowly" : ": come slowly") + lays;
							}
						}
					}
				}
				break;
			}
			case TargetKind.Carcass: {
				can = world_.canButcher(target_.creature, ref seconds);
				if (can.ok) targetText_ = can.message;
				else {
					life.Creature c = world_.life().find(target_.creature);
					if (c != null) targetText_ = "Dead " + ClientL.lowerFirst(world_.life().species().def(c.species).name);
				}
				int nShots = world_.lodgedIn(target_.creature);
				if (nShots != 0)
					targetText_ += "  (" + toStr(nShots) + (nShots == 1 ? " shot" : " shots") + " in it: butcher it to get them back)";
				key = "c" + toStr(target_.creature);
				break;
			}
			default: break;
		}
		if (!can.ok && !empty(can.message)) targetWhy_ = can.message;
		// Not aiming at it, but an animal close in front would take the food in your hand, or is yours.
		ItemStack handNow = pl.inv.slots[pl.hotbar];
		string handId = handNow.empty() ? "" : rules_.item(handNow.item).id;
		uint nearAnimal =
			target_.kind == TargetKind.Creature ? 0 : animalInFront(c =>
				c.tame || (world_.life().species().def(c.species).eats(handId) && world_.canFeed(c.id).ok));
		if (nearAnimal != 0 && empty(targetHint_)) {
			life.Creature c = world_.life().find(nearAnimal);
			string who = c.tame ? c.name : "the " + ClientL.lowerFirst(world_.life().species().def(c.species).name);
			if (world_.canFeed(nearAnimal).ok)
				targetHint_ = pc_.keys(Act.UseItem) + ": feed " + who + (c.tame ? "" : " to tame it");
			else if (world_.canMilk(nearAnimal).ok)
				targetHint_ = pc_.keys(Act.UseItem) + ": milk " + who;
			else if (world_.canShear(nearAnimal).ok)
				targetHint_ = pc_.keys(Act.UseItem) + ": shear " + who;
			if (c.tame)
				targetHint_ += (empty(targetHint_) ? "" : "    ") + pc_.keys(Act.Interact) + ": " + who + "'s card";
		}

		// Hold Block to raise your shield.
		{
			bool want = ((input && pc_.down(Act.Block)) || scriptBlock_) && !buildMode_ && !pl.dead;
			if (want && !pl.blocking && !blockWarned_) {
				Result b = world_.canBlock();
				if (!b.ok && !empty(b.message)) say(b.message, true);
				blockWarned_ = !b.ok;
			}
			if (!want) blockWarned_ = false;
			world_.setBlocking(want, forward());
		}

		// Hold the left button to work (not behind a raised shield).
		bool workKey = ((input && pc_.down(Act.Work)) || (scriptWork_ && !pl.dead)) && !buildMode_ && !pl.blocking;
		ItemStack inHand = pl.inv.slots[pl.hotbar];
		bool ranged = !inHand.empty() && rules_.weapon(inHand.item).ranged && !buildMode_;
		if (ranged) {
			// A bow or sling: hold to draw, let go to shoot.
			work_ = 0;
			workKey_ = "";
			if (workKey) {
				Result r = world_.drawWeapon(dt);
				if (!r.ok && !empty(r.message) && !drawWarned_) say(r.message, true);
				drawWarned_ = !r.ok;
			} else {
				drawWarned_ = false;
				if (pl.draw >= 0) {
					Result r = world_.loose(eye(), forward());
					if (!empty(r.message)) say(r.message, !r.ok);
				}
			}
		} else if (workKey && target_.kind == TargetKind.Creature) {
			// Hold to keep swinging: a blow each time what's in your hand is ready again.
			work_ = 0;
			workKey_ = "";
			if (pl.swing <= 0) {
				Result r = world_.strike(target_.creature, eye(), forward());
				if (r.ok) hitMarker_ = 0.25f;
				if (!empty(r.message)) say(r.message, !r.ok);
			}
		} else if (workKey && can.ok && !empty(key) && seconds > 0) {
			if (key != workKey_) {
				workKey_ = key;
				work_ = 0;
			}
			workNeeded_ = seconds;
			work_ += dt;
			if (work_ >= workNeeded_) {
				Result r = new Result();
				if (target_.kind == TargetKind.Feature) {
					r = world_.harvest(target_.feature.id);
					featureCache_.Remove(World.chunkKey((long)floor(target_.feature.x / ClientL.kChunkM),
					                                    (long)floor(target_.feature.z / ClientL.kChunkM)));
				} else if (target_.kind == TargetKind.Terrain) {
					r = tilling_ ? world_.till(target_.cell) : world_.dig(target_.cell, target_.face, walk_.sneaking);
					foreach (world.CellPos c in digArea_)
						featureCache_.Remove(World.chunkKey(floorDiv(c.x, World.kChunkCells), floorDiv(c.z, World.kChunkCells)));
					featureCache_.Remove(World.chunkKey(floorDiv(target_.cell.x, World.kChunkCells), floorDiv(target_.cell.z, World.kChunkCells)));
				} else if (target_.kind == TargetKind.Part) {
					r = world_.dismantle(target_.part);
				} else if (target_.kind == TargetKind.VesselPart) {
					r = world_.dismantleFrom(target_.vessel, target_.part);
					if (r.ok && world_.vessel(target_.vessel) == null) r.message += ": the boat is gone";
				} else if (target_.kind == TargetKind.Carcass) {
					r = world_.butcher(target_.creature);
				}
				say(r.message, !r.ok);
				work_ = 0;
				workKey_ = "";
			}
		} else {
			work_ = 0;
			workKey_ = "";
		}

		// Building ghost: on whatever's nearer along your aim, the world's constructions or a vessel's.
		ghost_ = new PlacementTry();
		ghostVessel_ = 0;
		if (buildMode_ && !held_.empty() && pl.inv.partCount(buildPart_, buildMaterial_) > 0) {
			var hit = new RayHit();
			DVec3 o = eye(), d = forward();
			var opt = new PlacerOptions();
			opt.leadCycle = leadCycle_;
			double limit = SurvivalWorld.kReach + 1;
			bool onWorld = world_.scene().raycast(new DVec3(o.x / kTickM, o.y / kTickM, o.z / kTickM), d, ref hit, null, limit / kTickM);
			uint vid = 0;
			var vhit = new RayHit();
			if (world_.raycastVessel(o, d, onWorld ? hit.t * kTickM : limit, ref vid, ref vhit)) {
				ghostVessel_ = vid;
				ghost_ = findPlacement(world_.vessel(vid).scene(), held_, vhit, opt);
			} else if (onWorld) {
				ghost_ = findPlacement(world_.scene(), held_, hit, opt);
			}
		}

		if (!input) return;
		ItemStack hand = pl.inv.slots[pl.hotbar];
		ItemDef handDef = hand.empty() ? null : rules_.item(hand.item);

		if (pc_.pressed(Act.CallPets)) {
			Result r = world_.callPets();
			say(r.message, !r.ok);
		}
		if (pc_.pressed(Act.Interact)) {
			uint pet = animalInFront(c => c.tame);
			if (pet != 0 && (target_.kind == TargetKind.Creature || target_.kind == TargetKind.None ||
			                 target_.kind == TargetKind.Terrain || target_.kind == TargetKind.Feature)) {
				petWindow_ = pet;
				petRelease_ = false;
				string nm = world_.life().find(petWindow_).name;
				petName_ = nm.Length > 31 ? nm.Substring(0, 31) : nm;  // (char petName_[32])
			} else if (target_.kind == TargetKind.Spent) {
				Result r = world_.pickUp(target_.spent);
				say(r.message, !r.ok);
			} else if (target_.kind == TargetKind.Part && world_.scene().find(target_.part) != null &&
			           rules_.parts().part(world_.scene().find(target_.part).Value.def).function.kind == "rudder") {
				uint vid = 0;
				Result r = world_.launch(target_.part, ref vid);
				say(r.ok ? r.message + ". " + pc_.keys(Act.Interact) + " at the rudder to take the helm" : r.message, !r.ok);
			} else if (target_.kind == TargetKind.VesselPart) {
				Vessel v = world_.vessel(target_.vessel);
				PartInstance? p = v != null ? v.scene().find(target_.part) : null;
				string fn = p != null ? rules_.parts().part(p.Value.def).function.kind : "";
				Result r = new Result();
				if (v != null && v.capsized()) r = world_.rightVessel(target_.vessel);
				else if (fn == "rudder") {
					r = world_.takeHelm(target_.vessel);
					if (r.ok) {
						r.message += ": " + pc_.keys(Act.Accelerate) + "/" + pc_.keys(Act.Brake) + " row, " + pc_.keys(Act.SteerLeft) +
						             "/" + pc_.keys(Act.SteerRight) + " steer, " + pc_.keys(Act.Sails) + " sails, " +
						             pc_.keys(Act.GetOut) + " leave";
						helmRudder_ = 0;
						aboard_ = target_.vessel;
					}
				} else if (fn == "anchor") r = world_.toggleAnchor(target_.vessel);
				if (!empty(r.message)) say(r.message, !r.ok);
			} else if (target_.kind == TargetKind.Station) stationWindow_ = target_.station;
			else if (target_.kind == TargetKind.Water || walk_.swimming) {
				Result r = world_.drinkWater();
				say(r.message, !r.ok);
			}
		}
		// The plot you aim at: its tilled earth, or the crop standing on it.
		bool plotCell(ref world.CellPos @out) {
			if (target_.kind == TargetKind.Terrain && world_.plotAt(target_.cell) != null) {
				@out = target_.cell;
				return true;
			}
			if (target_.kind == TargetKind.Feature) {
				Plot p = world_.plotOfFeature(target_.feature.id);
				if (p != null) {
					@out = p.cell;
					return true;
				}
			}
			return false;
		}
		if (buildMode_ ? pc_.pressed(Act.PlacePart) : pc_.pressed(Act.UseItem)) {
			Result r = new Result();
			bool acted = true;
			world.CellPos pc = new world.CellPos();  // (the C++ declares it in its else-if)
			if (buildMode_) {
				if (ghost_.valid) {
					foreach (PartInstance placed in placedParts(held_, ghost_.offset)) {
						PartInstance p = placed;
						p.material = buildMaterial_;
						r = ghostVessel_ != 0 ? world_.placePartOn(ghostVessel_, p) : world_.placePart(p);
					}
					if (r.ok) r.message = "";
				} else {
					r = Result.no(pl.inv.partCount(buildPart_, buildMaterial_) > 0 ? (empty(ghost_.reason) ? "It doesn't fit there" : ghost_.reason)
					                                                               : "You have none of those: make them at a workstation");
				}
			} else if (handDef != null && handDef.placesStation != kHand) {
				world.CellPos c = new world.CellPos();
				uint vid = 0;
				if (vesselStationGhost(ref vid, ref c)) r = world_.placeStationOn(vid, pl.hotbar, c, stationRot_);
				else r = stationGhost(ref c) ? world_.placeStation(pl.hotbar, c, stationRot_) : Result.no("Aim at flat ground");
			} else if (handDef != null && handDef.placesTerrain) {
				if (target_.kind == TargetKind.Terrain) {
					IVec3 n = ClientL.dirVec(target_.face);
					r = world_.placeTerrain(new world.CellPos(target_.cell.x + n.x, target_.cell.y + n.y, target_.cell.z + n.z), pl.hotbar);
					featureCache_.Remove(World.chunkKey(floorDiv(target_.cell.x, World.kChunkCells), floorDiv(target_.cell.z, World.kChunkCells)));
					if (r.ok) r.message = "";
				} else {
					r = Result.no("Aim at the ground");
				}
			} else if (handDef != null &&
			           (rules_.cropForSeed(hand.item) != kNoCrop || handDef.id == "pb:pot_of_water" || handDef.id == "pb:compost") &&
			           plotCell(ref pc)) {
				// Seeds sow the plot you aim at; a pot of water waters it; compost feeds it.
				r = handDef.id == "pb:pot_of_water" ? world_.water(pc, pl.hotbar)
				    : handDef.id == "pb:compost"    ? world_.fertilize(pc, pl.hotbar)
				                                     : world_.sow(pc, pl.hotbar);
				featureCache_.Remove(World.chunkKey(floorDiv(pc.x, World.kChunkCells), floorDiv(pc.z, World.kChunkCells)));
			} else if ((handDef == null || handDef.id != "pb:bucket" || world_.life() == null
			                ? 0u
			                : animalInFront(c => world_.canMilk(c.id).ok)) is uint cow && cow != 0) {
				r = world_.milk(cow);
			} else if ((handDef == null || !handDef.isTool || handDef.tool.kind != "shears" || world_.life() == null
			                ? 0u
			                : animalInFront(c => world_.canShear(c.id).ok)) is uint ewe && ewe != 0) {
				r = world_.shear(ewe);
			} else if ((handDef == null || !handDef.isFood || world_.life() == null
			                ? 0u
			                : animalInFront(c =>
			                      // Only one that would eat it now: a full pet leaves your food to you.
			                      world_.life().species().def(c.species).eats(handDef.id) && world_.canFeed(c.id).ok)) is uint eater &&
			           eater != 0) {
				// An animal that eats this, aimed at or close in front: feed it, to tame it or heal it.
				r = world_.feed(eater);
				if (r.ok && find(r.message, "is tame") != -1)
					r.message += " " + pc_.keys(Act.Interact) + " on it: its card. " + pc_.keys(Act.CallPets) + ": call your animals.";
			} else if (handDef != null && target_.kind == TargetKind.Creature &&
			           ((handDef.id == "pb:bucket" && !empty(world_.canMilk(target_.creature).message)) ||
			            (handDef.isTool && handDef.tool.kind == "shears" && !empty(world_.canShear(target_.creature).message)))) {
				r = handDef.id == "pb:bucket" ? world_.canMilk(target_.creature) : world_.canShear(target_.creature);
			} else if (handDef != null && handDef.wearable()) {
				r = world_.putOn(pl.hotbar);
			} else if (handDef != null && handDef.isFood) {
				r = world_.consume(pl.hotbar);
			} else if (handDef != null && handDef.id == "pb:fired_pot") {
				r = world_.fillPot(pl.hotbar);
			} else if (target_.kind == TargetKind.Water) {
				r = world_.drinkWater();
			} else if (target_.kind == TargetKind.Station) {
				stationWindow_ = target_.station;
			} else {
				acted = false;
			}
			if (acted) say(r.message, !r.ok);
		}
		if (buildMode_ && pc_.pressed(Act.NextStud)) ++leadCycle_;
	}

	// ---- Helpers for the interface ----

	// What a species eats to be tamed: "berries or roasted berries".
	public string foodList(life.SpeciesDef d) {
		string @out = "";
		for (int i = 0; i < d.tameFoods.Count; ++i) {
			ItemIndex it = rules_.findItem(d.tameFoods[i]);
			string name = it == kNoItem ? d.tameFoods[i] : ClientL.lowerFirst(rules_.item(it).name);
			@out += (i == 0 ? "" : i + 1 == d.tameFoods.Count ? " or " : ", ") + name;
		}
		return @out;
	}

	// The animal you mean: the one under the crosshair, else the nearest one close in front of you that `want` accepts
	// (small animals are hard to aim at). 0 if none.
	public uint animalInFront(Func<life.Creature, bool> want) {
		life.Ecosystem eco = world_.life();
		if (eco == null) return 0;
		if (target_.kind == TargetKind.Creature) {
			life.Creature t = eco.find(target_.creature);
			if (t != null && t.alive() && want(t)) return t.id;
		}
		DVec3 p = world_.player().pos, f = forward();
		double fl = hypot(f.x, f.z);
		if (fl < 1e-6) return 0;
		uint best = 0;
		double bestD = SurvivalWorld.kFeedReach;
		foreach (life.Creature c in eco.creatures()) {
			if (!c.alive() || c.mode == life.Mode.Burrowed) continue;
			DVec3 m = eco.center(c);
			double dx = m.x - p.x, dz = m.z - p.z, d = hypot(dx, dz);
			if (d > bestD || abs(m.y - p.y) > 2.5) continue;
			// Within about 60 degrees of where you look (anything right at your feet counts).
			if (d > 0.6 && (dx * f.x + dz * f.z) / (d * fl) < 0.5) continue;
			if (!want(c)) continue;
			best = c.id;
			bestD = d;
		}
		return best;
	}

	public int ammoCount(string kind) {  // in the pack
		int n = 0;
		foreach (ItemStack s in world_.player().inv.slots)
			if (!s.empty() && rules_.item(s.item).isAmmo && rules_.item(s.item).ammo.kind == kind) n += s.count;
		return n;
	}

	public string itemLabel(ItemIndex item) {
		// The name on up to two short lines, to fit a slot: "Stone axe" -> "Stone\naxe", "Roasted berries" -> "Roast.\nberries".
		string n = rules_.item(item).name;
		var words = new List<string>();
		string w = "";
		foreach (char ch in n) {
			if (ch == ' ') {
				if (!empty(w)) words.Add(w);
				w = "";
			} else {
				w += ch;
			}
		}
		if (!empty(w)) words.Add(w);
		static string fit(string x) {
			if (x.Length > 7) x = x.Substring(0, 5) + ".";
			return x;
		}
		if (words.Count == 0) return "";
		if (words.Count == 1) {
			// One long word goes over two lines: "Camp-" "fire", "Sling-" "shot".
			string one = words[0];
			if (one.Length <= 7) return one;
			int half = (one.Length + 1) / 2;
			return fit(one.Substring(0, half)) + "-\n" + fit(one.Substring(half));
		}
		string second = words[1];
		for (int i = 2; i < words.Count; ++i) second += " " + words[i];
		return fit(words[0]) + "\n" + fit(second);
	}
}
