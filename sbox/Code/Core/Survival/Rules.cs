// Survival rules: items, workstations, processes, and how construction parts are manufactured. All loaded from
// data/survival; nothing here knows about rendering or input.
// Port of src/survival/Rules.hpp/.cpp.
namespace PolyBrick;

public static partial class survival {
	public const ItemIndex kNoItem = 0xFFFF;
	public const StationIndex kHand = 0xFFFF;  // "made by hand": no station

	public struct ToolInfo {
		// Tools: axe, pick, shovel, hoe, knife, hammer. Weapons: spear, club, mace, sword, war_axe (melee); bow, sling,
		// slingshot, atlatl (ranged); javelin (thrown: the item is its own ammo, and stacks).
		public string kind = "";
		public int tier = 0;            // 0 stone or wood, 1 copper, 2 bronze
		public float speed = 1;
		public int durability = 100;
		// As a weapon (0 or empty: from the kind and tier; see Rules::weapon).
		public float damage = 0, reach = 0, swing = 0, stagger = -1, sweep = -1, charge = 0, stamina = 0;
		public string type = "";        // damage type id ("cut", "blunt", "pierce")
		// Ranged weapons: what they shoot and how hard.
		public string ammo = "";        // ammo kind: "arrow", "shot", "dart", "javelin"
		public float draw = 0;          // seconds to full draw
		public float launch = 0;        // metres per second at full draw
		public float power = 0;         // multiplies the ammo's damage
		public ToolInfo() {}
	}

	// Something a ranged weapon shoots: arrows for bows, stones for slings.
	public struct AmmoInfo {
		public string kind = "";        // matches ToolInfo::ammo
		public float damage = 8;        // at full draw, before the weapon's power
		public life.DamageType type = life.DamageType.Pierce;
		public float stagger = 0;       // seconds it stuns what it hits
		public float recover = 0.5f;    // chance you can pick it up again after it lands or hits
		public AmmoInfo() {}
	}

	// What a strike with the item in hand does to an animal.
	public struct WeaponStats {
		public float damage = 3;              // health taken per hit
		public float reach = 2.4f;            // metres
		public float swing = 0.55f;           // seconds between swings
		public life.DamageType type = life.DamageType.Blunt;
		public float stagger = 0;             // seconds a hit stuns the animal: it stops, and an attack it was winding up is lost
		public float sweep = 0;               // share of the damage dealt to other animals in the arc in front of you
		public float charge = 1;              // multiplies damage against an animal charging at you (set a spear)
		public float stamina = 3;             // stamina each swing costs
		// Ranged.
		public bool ranged = false;
		public string ammo = "";
		public float draw = 0, launch = 0, power = 1;
		public WeaponStats() {}
	}

	// Something worn: on the head or the body.
	public enum WornSlot : byte { Shield, Head, Body }
	public const int kWornSlots = 3;

	public struct ArmorInfo {
		public WornSlot slot = WornSlot.Body;
		// Share of a blow's damage taken away, by damage type. Bites count as half cut, half pierce; claws as cut;
		// stings as pierce (and the venom goes down with it).
		public float cut = 0, blunt = 0, pierce = 0;
		public float weight = 0;        // slows you a little and tires you sooner
		public float warmth = 0;        // degrees C added to how warm you feel: good in the cold, thirsty work in the heat
		public int durability = 200;    // damage it can soak up before it falls apart
		public ArmorInfo() {}
		public readonly float against(life.DamageType t) {
			switch (t) {
				case life.DamageType.Blunt: return blunt;
				case life.DamageType.Cut: case life.DamageType.Claw: return cut;
				case life.DamageType.Pierce: case life.DamageType.Sting: return pierce;
				case life.DamageType.Bite: return 0.5f * (cut + pierce);
			}
			return 0;
		}
	}

	public struct ShieldInfo {
		public float block = 0.5f;      // share of a blow from in front that it stops
		public float arc = 60;          // degrees either side of where you look that it covers
		public float stamina = 0.5f;    // stamina spent per point of damage stopped
		public float weight = 2;
		public int durability = 200;    // damage it can stop before it breaks
		public ShieldInfo() {}
	}

	public struct FoodInfo {
		public float hunger = 0, thirst = 0, health = 0;
		public float strength = 0;       // drink: how tipsy it makes you (0..100 added; wine 25, ale 15, kvass 5)
		public NutrientSet nutrients = new NutrientSet();  // what it adds to each food group
		public FoodInfo() {}
		public readonly bool nourishes() => nutrients[0] + nutrients[1] + nutrients[2] + nutrients[3] > 0;
	}

	public sealed record class ItemDef : ICloneable<ItemDef> {
		public string id = "", name = "", description = "";
		public int stack = 50;
		public float fuelSeconds = 0;
		public bool isTool = false;
		public ToolInfo tool = new ToolInfo();
		public bool isFood = false;
		public FoodInfo food = new FoodInfo();
		public bool isAmmo = false;
		public AmmoInfo ammo = new AmmoInfo();
		public bool isArmor = false;
		public ArmorInfo armor = new ArmorInfo();
		public bool isShield = false;
		public ShieldInfo shield = new ShieldInfo();
		public bool wearable() => isArmor || isShield;
		public WornSlot wornSlot() => isShield ? WornSlot.Shield : armor.slot;
		// Uses (tools) or damage (armour, shields) before it breaks; 0 for things that don't wear.
		public float maxDurability() =>
			isTool ? (float)tool.durability : isArmor ? (float)armor.durability : isShield ? (float)shield.durability : 0.0f;
		public ItemIndex returns = kNoItem;           // what is left after eating or drinking (an empty pot)
		// Spoiling (survival/Spoilage.hpp): days it keeps at 20 C (0: it doesn't spoil); dry foods keep longer in a sealed
		// jar; spoiled cooked food is less likely to make you ill; rotten food turns into rotsTo.
		public float shelf = 0;
		public bool dry = false, cooked = false;
		public ItemIndex rotsTo = kNoItem;
		public bool perishable() => shelf > 0;
		// Melting (ice, snow): days a lone piece lasts at 1 C above freezing (10 days at 1 C is a day at 10 C). Freshness is
		// how much is left; it's gone at 0. Pieces kept together last longer (see spoilStacks).
		public float melt = 0;
		public bool melts() => melt > 0;
		public bool wastes() => shelf > 0 || melt > 0;  // has a freshness that runs down
		public StationIndex placesStation = kHand;    // placing it puts down this station
		public bool placesTerrain = false;
		public world.Mat terrain = world.Mat.Air;     // placing it puts down this terrain cell
		public byte r = 200, g = 200, b = 200;
		ItemDef ICloneable<ItemDef>.Clone() => this with { };
	}

	public struct StationModel {
		public string mesh = "";
		public byte r = 255, g = 255, b = 255;
		public StationModel() {}
		public StationModel(string mesh) { this.mesh = mesh; }
	}

	public sealed record class StationDef : ICloneable<StationDef> {
		public string id = "", name = "";
		public ItemIndex item = kNoItem;
		public int[] footprint = { 3, 3, 3 };          // cells: x, z, and height in plates
		public bool fuel = false;
		public float warmth = 0, radius = 0;
		public StationIndex needsNearby = kHand;
		public bool hasLight = false;
		public byte[] light = { 255, 200, 150 };
		// A container: slots to keep things in, and how many times longer dry food keeps in it (a sealed jar).
		public int slots = 0;
		public float dryKeep = 1;
		// An icebox: while there's ice in it, it keeps food at kIceboxC, and its ice melts this many times slower than in
		// the open (0: not an icebox).
		public float insulation = 0;
		public bool container() => slots > 0;
		// Works only by day under open sky (a drying rack, a salt pan), faster when it's warm and dry.
		public bool sun = false;
		public List<StationModel> models = new(), modelsLit = new();
		StationDef ICloneable<StationDef>.Clone() {
			var c = this with { };
			c.footprint = copyArr(footprint);
			c.light = copyArr(light);
			c.models = copyList(models);
			c.modelsLit = copyList(modelsLit);
			return c;
		}
	}

	public struct Amount {
		public ItemIndex item = kNoItem;
		public int count = 1;
		public Amount() {}
		public Amount(ItemIndex item, int count) { this.item = item; this.count = count; }
	}

	// One output of a process: an item, or a construction part in a material.
	public struct Output {
		public ItemIndex item = kNoItem;
		public PartIndex part = kNoPart;
		public MaterialIndex material = 0;
		public int count = 1;
		public Output() {}
	}

	public sealed record class ProcessDef : ICloneable<ProcessDef> {
		public string id = "", name = "";
		public StationIndex station = kHand;
		public List<Amount> inputs = new();
		public List<string> tools = new();        // kinds needed; each wears by one use per batch
		public List<Output> outputs = new();
		public float seconds = 1;
		public bool isPart = false;               // generated from manufacturing.json
		ProcessDef ICloneable<ProcessDef>.Clone() {
			var c = this with { };
			c.inputs = copyList(inputs);
			c.tools = new List<string>(tools);
			c.outputs = copyList(outputs);
			return c;
		}
	}

	public sealed record class ManufacturingRule : ICloneable<ManufacturingRule> {
		public MaterialIndex material = 0;
		public StationIndex station = kHand;
		public ItemIndex input = kNoItem;
		public float cellsPerItem = 6;
		public List<string> tools = new();
		public float baseSeconds = 2, secondsPerCell = 0.25f;
		ManufacturingRule ICloneable<ManufacturingRule>.Clone() {
			var c = this with { };
			c.tools = new List<string>(tools);
			return c;
		}
	}

	// A farmed crop (data/survival/crops.json). Sown on a tilled plot from its seed item, it grows a share 1/days each
	// day whose mean temperature is in its range while the plot is wet and not worn out, and is killed by a night below
	// killBelow unless it overwinters (then it only waits). Ripe, it gives its yields, which include its seed.
	public struct CropYield {
		public ItemIndex item = kNoItem;
		public int min = 1, max = 1;
		public CropYield() {}
	}
	public sealed record class CropDef : ICloneable<CropDef> {
		public string id = "", name = "", kind = "";  // kind: grain, root, tuber, bulb, leaf, legume; bush, vine, tree (perennials)
		public ItemIndex seed = kNoItem;              // what sows (or plants) it
		public int days = 10;                         // days from sowing to ripe (a perennial: to grown and able to bear)
		public float tempMin = 5, tempMax = 30;       // daily mean, degrees C
		public float killBelow = 0;                   // a night this cold kills it (tender 0, hardy -8, very hardy -12)
		public bool overwinters = false;              // never killed by cold: it lies dormant until it's warm enough
		public float wetDays = 2;                     // days a watering keeps the plot wet (low 3, medium 2, high 1.5)
		public List<CropYield> yields = new();
		public int fertilityTake = 20;                // what a harvest takes from the plot (0..100)
		public int fertilityGive = 0;                 // what a legume gives back
		public string[] stages = { "", "", "", "" };  // feature ids of its four growth stages (data/world/features.json)
		public byte sowSeasons = 15;                  // when to sow (for the help; the temperatures decide)
		public string sowNote = "", wildNote = "";    // "Spring; or autumn as winter wheat", "Wild wheat (grasslands)"
		// Perennials (bushes, vines, fruit trees): the plant stays after picking and sets fruit once a season, in its fruit
		// seasons, once it's grown; the fruit hangs for kRotDays and then drops.
		public bool perennial = false;
		public byte fruitSeasons = 0;                 // season bits (spring 1, summer 2, autumn 4, winter 8)
		public bool chill = false;                    // sets fruit only after a freezing night since it last bore (apples)
		public bool lateFrost = false;                // a freezing night just before its fruit season takes that crop (peaches)
		CropDef ICloneable<CropDef>.Clone() {
			var c = this with { };
			c.yields = copyList(yields);
			c.stages = copyArr(stages);
			return c;
		}
	}
	public const CropIndex kNoCrop = 0xFFFF;

	public sealed class Rules {
		// Loads data/survival/{items,stations,processes,manufacturing,crops}.json from `dir`, against a loaded part
		// library.
		public bool load(string dir, PartLibrary parts, ref string errors) {
			parts_ = parts;
			items_.Clear();
			itemIds_.Clear();
			stations_.Clear();
			processes_.Clear();
			processIds_.Clear();
			manufacturing_.Clear();
			partProcesses_.Clear();
			crops_.Clear();
			bool ok = loadItems(dir + "/items.json", ref errors);
			ok = loadStations(dir + "/stations.json", ref errors) && ok;
			ok = loadProcesses(dir + "/processes.json", ref errors) && ok;
			ok = loadManufacturing(dir + "/manufacturing.json", ref errors) && ok;
			ok = loadCrops(dir + "/crops.json", ref errors) && ok;

			digItems_.Clear();
			for (int i = 0; i < world.kMatCount; ++i) digItems_.Add(kNoItem);
			for (int m = 0; m < world.kMatCount; ++m) {
				string id = world.matInfo((world.Mat)m).digItem;
				if (!empty(id)) {
					digItems_[m] = findItem(id);
					if (digItems_[m] == kNoItem) {
						errors += dir + "/items.json: terrain material " + world.matInfo((world.Mat)m).id + " digs up " + id +
						          ", which is not an item\n";
						ok = false;
					}
				}
			}
			return ok;
		}

		public PartLibrary parts() => parts_;
		public List<ItemDef> items() => items_;
		public ItemDef item(ItemIndex i) => items_[i];
		public ItemIndex findItem(string id) => itemIds_.TryGetValue(id ?? "", out ItemIndex v) ? v : kNoItem;
		public List<StationDef> stations() => stations_;
		public StationDef station(StationIndex i) => stations_[i];
		public StationIndex findStation(string id) {
			for (int i = 0; i < stations_.Count; ++i)
				if (stations_[i].id == id) return (StationIndex)i;
			return kHand;
		}
		public List<ProcessDef> processes() => processes_;
		public ProcessDef process(ProcessIndex i) => processes_[(int)i];
		public ProcessIndex findProcess(string id) =>   // processes_.size() if missing
			processIds_.TryGetValue(id ?? "", out ProcessIndex v) ? v : (ProcessIndex)processes_.Count;
		public List<ManufacturingRule> manufacturing() => manufacturing_;
		public List<CropDef> crops() => crops_;
		public CropDef crop(CropIndex i) => crops_[i];
		public CropIndex findCrop(string id) {
			for (int i = 0; i < crops_.Count; ++i)
				if (crops_[i].id == id) return (CropIndex)i;
			return kNoCrop;
		}
		public CropIndex cropForSeed(ItemIndex seed) {  // the crop this item sows, or kNoCrop
			if (seed == kNoItem) return kNoCrop;
			for (int i = 0; i < crops_.Count; ++i)
				if (crops_[i].seed == seed) return (CropIndex)i;
			return kNoCrop;
		}

		// The process that makes `part` in `material`, or processes().size() if it can't be made.
		public ProcessIndex partProcess(PartIndex part, MaterialIndex material) =>
			partProcesses_.TryGetValue(((ulong)part << 16) | material, out ProcessIndex v) ? v : (ProcessIndex)processes_.Count;
		// A part's size in cells (studs x studs x plates), which sets its cost.
		public static int partCells(PartDef d) {
			TickBox b = d.bounds;
			long sx = G.max(1L, (b.max.x - b.min.x + kTicksPerStud - 1) / kTicksPerStud);
			long sz = G.max(1L, (b.max.z - b.min.z + kTicksPerStud - 1) / kTicksPerStud);
			long sy = G.max(1L, (b.max.y - b.min.y + kTicksPerPlate - 1) / kTicksPerPlate);
			return (int)(sx * sz * sy);
		}

		// What digging a terrain cell gives, and what placing an item puts down.
		public ItemIndex digItem(world.Mat m) {
			int i = (int)m;
			return i < digItems_.Count ? digItems_[i] : kNoItem;
		}

		// Striking with an item (kNoItem: bare hands).
		public WeaponStats weapon(ItemIndex item) {
			var w = new WeaponStats();  // bare hands
			if (item == kNoItem || item >= items_.Count || !items_[item].isTool) return w;
			ToolInfo t = items_[item].tool;
			foreach (RulesL.Kind k in RulesL.kinds)
				if (t.kind == k.kind) {
					w.damage = k.damage * (1.0f + 0.3f * (float)t.tier);
					w.reach = k.reach;
					w.swing = k.swing;
					w.type = k.type;
					w.stagger = k.stagger;
					w.sweep = k.sweep;
					w.charge = k.charge;
					w.stamina = k.stamina;
				}
			if (t.damage > 0) w.damage = t.damage;
			if (t.reach > 0) w.reach = t.reach;
			if (t.swing > 0) w.swing = t.swing;
			if (t.stagger >= 0) w.stagger = t.stagger;
			if (t.sweep >= 0) w.sweep = t.sweep;
			if (t.charge > 0) w.charge = t.charge;
			if (t.stamina > 0) w.stamina = t.stamina;
			if (!empty(t.type)) life.damageTypeFromId(t.type, ref w.type);
			if (!empty(t.ammo)) {
				w.ranged = true;
				w.ammo = t.ammo;
				w.draw = t.draw > 0 ? t.draw : 0.8f;
				w.launch = t.launch > 0 ? t.launch : 40.0f;
				w.power = t.power > 0 ? t.power : 1.0f;
			}
			return w;
		}

		bool loadItems(string path, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(path, ref errors)) return false;
			if (!RulesL.header(doc.root(), "polybrick.items", path, ref errors)) return false;
			bool ok = true;
			var returns = new List<(ItemIndex i, string id)>();
			var rotsTo = new List<(ItemIndex i, string id)>();
			foreach (json.Value v in doc.root().get("items").items()) {
				var d = new ItemDef();
				d.id = v.str("id");
				d.name = v.str("name", d.id);
				d.description = v.str("description");
				if (empty(d.id) || itemIds_.ContainsKey(d.id)) {
					errors += path + ": an item has a missing or repeated id \"" + d.id + "\"\n";
					ok = false;
					continue;
				}
				d.fuelSeconds = (float)v.number("fuel", 0);
				json.Value t = v.get("tool");
				if (t.exists()) {
					d.isTool = true;
					d.tool.kind = t.str("kind");
					d.tool.tier = (int)t.integer("tier", 0);
					d.tool.speed = (float)t.number("speed", 1);
					d.tool.durability = (int)t.integer("durability", 100);
					d.tool.damage = (float)t.number("damage", 0);
					d.tool.reach = (float)t.number("reach", 0);
					d.tool.swing = (float)t.number("swing", 0);
					d.tool.stagger = (float)t.number("stagger", -1);
					d.tool.sweep = (float)t.number("sweep", -1);
					d.tool.charge = (float)t.number("charge", 0);
					d.tool.stamina = (float)t.number("stamina", 0);
					d.tool.type = t.str("type");
					d.tool.ammo = t.str("ammo");
					d.tool.draw = (float)t.number("draw", 0);
					d.tool.launch = (float)t.number("launch", 0);
					d.tool.power = (float)t.number("power", 0);
					var dt = life.DamageType.Blunt;
					if (!empty(d.tool.type) && !life.damageTypeFromId(d.tool.type, ref dt)) {
						errors += path + ": item " + d.id + ": unknown damage type '" + d.tool.type + "'\n";
						ok = false;
					}
				}
				json.Value am = v.get("ammo");
				if (am.exists()) {
					d.isAmmo = true;
					d.ammo.kind = am.str("kind");
					d.ammo.damage = (float)am.number("damage", 8);
					d.ammo.stagger = (float)am.number("stagger", 0);
					d.ammo.recover = (float)am.number("recover", 0.5);
					string ty = am.str("type", "pierce");
					if (empty(d.ammo.kind) || !life.damageTypeFromId(ty, ref d.ammo.type)) {
						errors += path + ": item " + d.id + ": ammo needs a kind and a known damage type\n";
						ok = false;
					}
				}
				{
					json.Value a = v.get("armor");
					if (a.exists()) {
						d.isArmor = true;
						string slot = a.str("slot", "body");
						if (slot == "head") d.armor.slot = WornSlot.Head;
						else if (slot == "body") d.armor.slot = WornSlot.Body;
						else {
							errors += path + ": item " + d.id + ": armour slot must be head or body\n";
							ok = false;
						}
						d.armor.cut = (float)a.number("cut", 0);
						d.armor.blunt = (float)a.number("blunt", 0);
						d.armor.pierce = (float)a.number("pierce", 0);
						d.armor.weight = (float)a.number("weight", 0);
						d.armor.warmth = (float)a.number("warmth", 0);
						d.armor.durability = (int)a.integer("durability", 200);
						foreach (float x in new[] { d.armor.cut, d.armor.blunt, d.armor.pierce })
							if (x < 0 || x > 0.9f) {
								errors += path + ": item " + d.id + ": armour protection must be 0..0.9\n";
								ok = false;
								break;
							}
					}
				}
				{
					json.Value sh = v.get("shield");
					if (sh.exists()) {
						d.isShield = true;
						d.shield.block = (float)sh.number("block", 0.5);
						d.shield.arc = (float)sh.number("arc", 60);
						d.shield.stamina = (float)sh.number("stamina", 0.5);
						d.shield.weight = (float)sh.number("weight", 2);
						d.shield.durability = (int)sh.integer("durability", 200);
						if (d.shield.block <= 0 || d.shield.block > 1) {
							errors += path + ": item " + d.id + ": a shield blocks a share of 0..1\n";
							ok = false;
						}
					}
				}
				d.stack = (int)v.integer("stack", d.isTool || d.isArmor || d.isShield ? 1 : 50);
				if (d.stack < 1) d.stack = 1;
				json.Value f = v.get("food");
				if (f.exists()) {
					d.isFood = true;
					d.food.hunger = (float)f.number("hunger", 0);
					d.food.thirst = (float)f.number("thirst", 0);
					d.food.health = (float)f.number("health", 0);
					d.food.strength = (float)f.number("strength", 0);
					for (int n = 0; n < kNutrients; ++n) d.food.nutrients[n] = (float)f.number(nutrientId((Nutrient)n), 0);
					foreach (string k in f.keys()) {
						Nutrient x = Nutrient.Protein;
						if (k != "hunger" && k != "thirst" && k != "health" && k != "strength" && !nutrientFromId(k, ref x)) {
							errors += path + ": item " + d.id + ": unknown food value '" + k + "'\n";
							ok = false;
						}
					}
				}
				string place = v.str("place");
				if (!empty(place)) {
					world.Mat m = world.Mat.Air;
					if (world.matFromId(place, ref m)) {
						d.placesTerrain = true;
						d.terrain = m;
					} else {
						// A station: loadStations (which runs next) claims the item, and reports it if no station does.
						d.placesStation = RulesL.kUnresolvedStation;
					}
				}
				RulesL.rgb(v.get("color"), ref d.r, ref d.g, ref d.b);
				string ret = v.str("returns");
				if (!empty(ret)) returns.Add(((ItemIndex)items_.Count, ret));
				d.shelf = (float)v.number("shelf", 0);
				d.dry = v.get("dry").asBool(false);
				d.cooked = v.get("cooked").asBool(false);
				if (d.shelf < 0) {
					errors += path + ": item " + d.id + ": shelf (days it keeps) can't be negative\n";
					ok = false;
					d.shelf = 0;
				}
				d.melt = (float)v.number("melt", 0);
				if (d.melt < 0 || (d.melt > 0 && d.shelf > 0)) {
					errors += path + ": item " + d.id + ": melt (days a piece lasts at 1 C) must be positive, and not on food that spoils\n";
					ok = false;
					d.melt = 0;
				}
				if (d.shelf > 0) rotsTo.Add(((ItemIndex)items_.Count, v.str("rotsTo", "pb:rot")));
				itemIds_[d.id] = (ItemIndex)items_.Count;
				items_.Add(d);
			}
			foreach (var (i, id) in returns) {
				items_[i].returns = findItem(id);
				if (items_[i].returns == kNoItem) {
					errors += path + ": " + items_[i].id + " returns unknown item " + id + "\n";
					ok = false;
				}
			}
			// Rotten food turns into rot (or what the item says), which must not spoil itself.
			foreach (var (i, id) in rotsTo) {
				items_[i].rotsTo = findItem(id);
				if (items_[i].rotsTo == kNoItem || items_[i].rotsTo == i || items_[items_[i].rotsTo].shelf > 0) {
					errors += path + ": " + items_[i].id + " rots into " + id + ", which is not an item that keeps\n";
					ok = false;
					items_[i].rotsTo = kNoItem;
				}
			}
			return ok;
		}

		bool loadStations(string path, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(path, ref errors)) return false;
			if (!RulesL.header(doc.root(), "polybrick.stations", path, ref errors)) return false;
			bool ok = true;
			var nearby = new List<(StationIndex i, string id)>();
			foreach (json.Value v in doc.root().get("stations").items()) {
				var d = new StationDef();
				d.id = v.str("id");
				d.name = v.str("name", d.id);
				if (empty(d.id) || findStation(d.id) != kHand) {
					errors += path + ": a station has a missing or repeated id \"" + d.id + "\"\n";
					ok = false;
					continue;
				}
				d.item = findItem(v.str("item"));
				if (d.item == kNoItem) {
					errors += path + ": station " + d.id + " names an unknown item\n";
					ok = false;
				}
				long[] fp = { 3, 3, 3 };
				v.get("footprint").ints(fp, 3);
				for (int k = 0; k < 3; ++k) d.footprint[k] = (int)G.clamp(fp[k], 1L, 64L);
				d.fuel = v.get("fuel").asBool(false);
				d.warmth = (float)v.number("warmth", 0);
				d.radius = (float)v.number("radius", 0);
				if (v.get("light").exists()) {
					d.hasLight = true;
					RulesL.rgb(v.get("light"), ref d.light[0], ref d.light[1], ref d.light[2]);
				}
				foreach (json.Value m in v.get("models").items()) {
					var sm = new StationModel(m.str("mesh"));
					RulesL.rgb(m.get("color"), ref sm.r, ref sm.g, ref sm.b);
					d.models.Add(sm);
				}
				foreach (json.Value m in v.get("modelsLit").items()) {
					var sm = new StationModel(m.str("mesh"));
					RulesL.rgb(m.get("color"), ref sm.r, ref sm.g, ref sm.b);
					d.modelsLit.Add(sm);
				}
				{
					json.Value c = v.get("container");
					if (c.exists()) {
						d.slots = (int)G.clamp(c.integer("slots", 9), 1L, 54L);
						d.dryKeep = (float)G.max(1.0, c.number("dry", 1));
						d.insulation = (float)G.max(0.0, c.number("insulation", 0));
					}
				}
				d.sun = v.get("sun").asBool(false);
				string nb = v.str("needsNearby");
				if (!empty(nb)) nearby.Add(((StationIndex)stations_.Count, nb));
				if (d.item != kNoItem) items_[d.item].placesStation = (StationIndex)stations_.Count;
				stations_.Add(d);
			}
			foreach (var (i, id) in nearby) {
				stations_[i].needsNearby = findStation(id);
				if (stations_[i].needsNearby == kHand) {
					errors += path + ": station " + stations_[i].id + " needs unknown station " + id + "\n";
					ok = false;
				}
			}
			// Every item that says it places a station must have been claimed by one.
			foreach (ItemDef it in items_)
				if (it.placesStation == RulesL.kUnresolvedStation) {
					errors += path + ": item " + it.id + " places a station that doesn't exist\n";
					ok = false;
				}
			return ok;
		}

		bool loadProcesses(string path, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(path, ref errors)) return false;
			if (!RulesL.header(doc.root(), "polybrick.processes", path, ref errors)) return false;
			bool ok = true;
			string errs = errors;
			foreach (json.Value v in doc.root().get("processes").items()) {
				var d = new ProcessDef();
				d.id = v.str("id");
				d.name = v.str("name", d.id);
				void fail(string why) {
					errs += path + ": process " + d.id + ": " + why + "\n";
					ok = false;
				}
				if (empty(d.id) || processIds_.ContainsKey(d.id)) {
					fail("missing or repeated id");
					continue;
				}
				string st = v.str("station", "hand");
				d.station = st == "hand" ? kHand : findStation(st);
				if (st != "hand" && d.station == kHand) fail("unknown station " + st);
				d.seconds = (float)G.max(0.1, v.number("seconds", 1));
				d.tools = RulesL.strings(v.get("tools"));
				foreach (json.Value a in v.get("inputs").items()) {
					var amt = new Amount(findItem(a.str("item")), (int)a.integer("count", 1));
					if (amt.item == kNoItem) fail("unknown input " + a.str("item"));
					else d.inputs.Add(amt);
				}
				foreach (json.Value a in v.get("outputs").items()) {
					var o = new Output();
					o.item = findItem(a.str("item"));
					o.count = (int)a.integer("count", 1);
					if (o.item == kNoItem) fail("unknown output " + a.str("item"));
					else d.outputs.Add(o);
				}
				if (d.outputs.Count == 0) fail("makes nothing");
				processIds_[d.id] = (ProcessIndex)processes_.Count;
				processes_.Add(d);
			}
			errors = errs;
			return ok;
		}

		bool loadManufacturing(string path, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(path, ref errors)) return false;
			if (!RulesL.header(doc.root(), "polybrick.manufacturing", path, ref errors)) return false;
			bool ok = true;
			string errs = errors;
			foreach (json.Value v in doc.root().get("materials").items()) {
				var r = new ManufacturingRule();
				string mat = v.str("material");
				r.material = parts_.findMaterial(mat);
				r.station = findStation(v.str("station"));
				r.input = findItem(v.str("input"));
				if (r.material == kNone16 || r.station == kHand || r.input == kNoItem) {
					errs += path + ": the rule for " + mat + " names an unknown material, station or input\n";
					ok = false;
					continue;
				}
				r.cellsPerItem = (float)G.max(0.1, v.number("cellsPerItem", 6));
				r.tools = RulesL.strings(v.get("tools"));
				r.baseSeconds = (float)v.number("baseSeconds", 2);
				r.secondsPerCell = (float)v.number("secondsPerCell", 0.25);
				manufacturing_.Add(r);
			}
			// Parts with recipes of their own (boat parts: a sail is cloth and cordage, not so many planks).
			var ownRecipe = new bool[parts_.parts().Count];
			foreach (json.Value v in doc.root().get("parts").items()) {
				string id = v.str("part"), mat = v.str("material");
				var d = new ProcessDef();
				var o = new Output();
				o.part = parts_.findPart(id);
				o.material = parts_.findMaterial(mat);
				d.station = findStation(v.str("station"));
				void fail(string why) {
					errs += path + ": the recipe for " + id + ": " + why + "\n";
					ok = false;
				}
				if (o.part == kNoPart || o.material == kNone16 || d.station == kHand) {
					fail("names an unknown part, material or station");
					continue;
				}
				PartDef pd = parts_.part(o.part);
				if (!pd.materials.Contains(o.material)) {
					fail("the part can't be made in " + mat);
					continue;
				}
				foreach (json.Value a in v.get("inputs").items()) {
					var amt = new Amount(findItem(a.str("item")), (int)a.integer("count", 1));
					if (amt.item == kNoItem || amt.count < 1) fail("unknown input " + a.str("item"));
					else d.inputs.Add(amt);
				}
				if (d.inputs.Count == 0) {
					fail("needs inputs");
					continue;
				}
				d.id = "make:" + pd.id + ":" + parts_.material(o.material).id;
				d.name = pd.name;
				d.tools = RulesL.strings(v.get("tools"));
				d.seconds = (float)G.max(0.1, v.number("seconds", 10));
				d.isPart = true;
				d.outputs.Add(o);
				ownRecipe[o.part] = true;
				partProcesses_[((ulong)o.part << 16) | o.material] = (ProcessIndex)processes_.Count;
				processIds_[d.id] = (ProcessIndex)processes_.Count;
				processes_.Add(d);
			}
			errors = errs;
			// One process per (part, material) the part allows and a rule covers.
			foreach (ManufacturingRule r in manufacturing_) {
				MaterialDef md = parts_.material(r.material);
				for (PartIndex pi = 0; pi < parts_.parts().Count; ++pi) {
					PartDef pd = parts_.part(pi);
					if (ownRecipe[pi]) continue;
					if (!pd.materials.Contains(r.material)) continue;
					int cells = partCells(pd);
					var d = new ProcessDef();
					d.id = "make:" + pd.id + ":" + md.id;
					d.name = pd.name + " (" + md.name + ")";
					d.station = r.station;
					d.inputs.Add(new Amount(r.input, G.max(1, (int)G.ceil(cells / r.cellsPerItem - 1e-9))));
					d.tools = new List<string>(r.tools);
					var o = new Output();
					o.part = pi;
					o.material = r.material;
					o.count = 1;
					d.outputs.Add(o);
					d.seconds = r.baseSeconds + r.secondsPerCell * (float)cells;
					d.isPart = true;
					partProcesses_[((ulong)pi << 16) | r.material] = (ProcessIndex)processes_.Count;
					processIds_[d.id] = (ProcessIndex)processes_.Count;
					processes_.Add(d);
				}
			}
			return ok;
		}

		bool loadCrops(string path, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(path, ref errors)) return false;
			if (!RulesL.header(doc.root(), "polybrick.crops", path, ref errors)) return false;
			bool ok = true;
			string errs = errors;
			foreach (json.Value v in doc.root().get("crops").items()) {
				var d = new CropDef();
				d.id = v.str("id");
				d.name = v.str("name", d.id);
				d.kind = v.str("kind", "root");
				if (empty(d.id) || findCrop(d.id) != kNoCrop) {
					errs += path + ": a crop has a missing or repeated id \"" + d.id + "\"\n";
					ok = false;
					continue;
				}
				ItemIndex item(string id, string what) {
					ItemIndex it = findItem(id);
					if (it == kNoItem) {
						errs += path + ": crop " + d.id + ": " + what + " \"" + id + "\" is not an item\n";
						ok = false;
					}
					return it;
				}
				d.seed = item(v.str("seed"), "seed");
				d.days = G.max(1, (int)v.integer("days", 10));
				double[] range = { 5, 30 };
				json.Value g = v.get("grows");
				if (g.isArray() && g.size() >= 2) {
					range[0] = g.at(0).asNumber(5);
					range[1] = g.at(1).asNumber(30);
				}
				d.tempMin = (float)range[0];
				d.tempMax = (float)range[1];
				string frost = v.str("frost", "tender");
				if (frost == "tender") d.killBelow = 0;
				else if (frost == "hardy") d.killBelow = -8;
				else if (frost == "very_hardy") d.killBelow = -12;
				else if (frost == "overwinters") d.overwinters = true;
				else {
					errs += path + ": crop " + d.id + ": unknown frost \"" + frost + "\" (tender, hardy, very_hardy or overwinters)\n";
					ok = false;
				}
				string water = v.str("water", "medium");
				d.wetDays = water == "low" ? 3.0f : water == "high" ? 1.5f : 2.0f;
				if (water != "low" && water != "medium" && water != "high") {
					errs += path + ": crop " + d.id + ": unknown water need \"" + water + "\" (low, medium or high)\n";
					ok = false;
				}
				foreach (json.Value y in v.get("yields").items()) {
					var cy = new CropYield();
					cy.item = item(y.str("item"), "yield");
					cy.min = (int)y.integer("min", 1);
					cy.max = (int)y.integer("max", cy.min);
					if (cy.item != kNoItem) d.yields.Add(cy);
				}
				if (d.yields.Count == 0) {
					errs += path + ": crop " + d.id + " yields nothing\n";
					ok = false;
				}
				d.fertilityTake = (int)v.integer("fertilityTake", 20);
				d.fertilityGive = (int)v.integer("fertilityGive", 0);
				json.Value st = v.get("stages");
				if (!st.isArray() || st.size() != 4) {
					errs += path + ": crop " + d.id + " needs four growth stages\n";
					ok = false;
				} else {
					for (int i = 0; i < 4; ++i) d.stages[i] = st.at(i).asString();
				}
				json.Value sow = v.get("sow");
				if (sow.isArray()) {
					d.sowSeasons = 0;
					foreach (json.Value n in sow.items())
						for (int i = 0; i < 4; ++i)
							if (n.asString() == RulesL.kSeasonNames[i]) d.sowSeasons |= (byte)(1 << i);
				}
				d.sowNote = v.str("sowNote");
				d.wildNote = v.str("wildNote");
				d.perennial = v.get("perennial").asBool(false);
				json.Value fruit = v.get("fruit");
				if (fruit.isArray()) {
					foreach (json.Value n in fruit.items())
						for (int i = 0; i < 4; ++i)
							if (n.asString() == RulesL.kSeasonNames[i]) d.fruitSeasons |= (byte)(1 << i);
				}
				if (d.perennial && d.fruitSeasons == 0) {
					errs += path + ": perennial crop " + d.id + " bears in no season (fruit: [\"autumn\", ...])\n";
					ok = false;
				}
				d.chill = v.get("chill").asBool(false);
				d.lateFrost = v.get("lateFrost").asBool(false);
				crops_.Add(d);
			}
			errors = errs;
			return ok;
		}

		PartLibrary parts_ = null;
		readonly List<ItemDef> items_ = new();
		readonly Dictionary<string, ItemIndex> itemIds_ = new();
		readonly List<StationDef> stations_ = new();
		readonly List<ProcessDef> processes_ = new();
		readonly Dictionary<string, ProcessIndex> processIds_ = new();
		readonly List<ManufacturingRule> manufacturing_ = new();
		readonly List<CropDef> crops_ = new();
		readonly Dictionary<ulong, ProcessIndex> partProcesses_ = new();  // (part << 16 | material) -> process
		readonly List<ItemIndex> digItems_ = new();
	}
}

file static class RulesL {
	public const StationIndex kUnresolvedStation = 0xFFFE;

	public static bool header(json.Value root, string format, string path, ref string errors) {
		if (root.str("format") != format) {
			errors += path + ": expected \"format\": \"" + format + "\"\n";
			return false;
		}
		if (root.integer("version", 0) != 1) {
			errors += path + ": unsupported version (this build reads version 1)\n";
			return false;
		}
		return true;
	}

	public static void rgb(json.Value v, ref byte r, ref byte g, ref byte b) {
		long[] c = { r, g, b };
		if (v.ints(c, 3)) {
			r = (byte)G.clamp(c[0], 0L, 255L);
			g = (byte)G.clamp(c[1], 0L, 255L);
			b = (byte)G.clamp(c[2], 0L, 255L);
		}
	}

	public static List<string> strings(json.Value arr) {
		var @out = new List<string>();
		foreach (json.Value v in arr.items()) @out.Add(v.asString());
		return @out;
	}

	public static readonly string[] kSeasonNames = { "spring", "summer", "autumn", "winter" };

	public readonly struct Kind {
		public readonly string kind;
		public readonly float damage, reach, swing;
		public readonly life.DamageType type;
		public readonly float stagger, sweep, charge, stamina;
		public Kind(string kind, float damage, float reach, float swing, life.DamageType type, float stagger, float sweep, float charge,
		            float stamina) {
			this.kind = kind; this.damage = damage; this.reach = reach; this.swing = swing; this.type = type;
			this.stagger = stagger; this.sweep = sweep; this.charge = charge; this.stamina = stamina;
		}
	}
	// Base values at tier 0; each tier adds 30% damage.
	public static readonly Kind[] kinds = {
		new("knife", 7, 2.6f, 0.45f, life.DamageType.Cut, 0, 0, 1, 2),          new("axe", 10, 3.0f, 0.75f, life.DamageType.Cut, 0, 0, 1, 3.5f),
		new("pick", 9, 3.0f, 0.8f, life.DamageType.Pierce, 0, 0, 1, 3.5f),     new("hammer", 9, 2.8f, 0.75f, life.DamageType.Blunt, 0.4f, 0, 1, 3.5f),
		new("shovel", 6, 3.0f, 0.7f, life.DamageType.Blunt, 0.2f, 0, 1, 3),     new("spear", 15, 3.6f, 0.7f, life.DamageType.Pierce, 0, 0, 1.6f, 3),
		new("hoe", 6, 3.0f, 0.7f, life.DamageType.Blunt, 0.2f, 0, 1, 3),        new("sickle", 8, 2.7f, 0.5f, life.DamageType.Cut, 0, 0.3f, 1, 2.5f),
		new("flail", 8, 3.0f, 0.85f, life.DamageType.Blunt, 0.5f, 0, 1, 4),     new("shears", 6, 2.5f, 0.45f, life.DamageType.Cut, 0, 0, 1, 2),
		new("club", 9, 2.8f, 0.8f, life.DamageType.Blunt, 0.6f, 0, 1, 4),       new("mace", 13, 2.8f, 0.85f, life.DamageType.Blunt, 0.9f, 0, 1, 5),
		new("sword", 12, 3.0f, 0.5f, life.DamageType.Cut, 0, 0.5f, 1, 3),       new("war_axe", 17, 3.2f, 0.95f, life.DamageType.Cut, 0.3f, 0.35f, 1, 6),
		new("bow", 3, 2.4f, 0.6f, life.DamageType.Blunt, 0, 0, 1, 2),           new("sling", 2, 2.4f, 0.55f, life.DamageType.Blunt, 0, 0, 1, 2),
		new("javelin", 9, 3.0f, 0.65f, life.DamageType.Pierce, 0, 0, 1.3f, 3),  new("atlatl", 3, 2.4f, 0.6f, life.DamageType.Blunt, 0, 0, 1, 2),
		new("slingshot", 2, 2.4f, 0.5f, life.DamageType.Blunt, 0, 0, 1, 2),
	};
}
