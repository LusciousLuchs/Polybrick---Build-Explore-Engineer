// src/life/Species.hpp/.cpp. Wildlife species: what each animal is (data/life/species.json) and which behaviours it
// has. A species is data plus behaviour code: the numbers (size, speed, senses, attack, where it lives) come from the
// file, and its traits switch on behaviours written in Ecosystem.cs (a rabbit freezes and then zig-zags, a bear rears up
// before it charges, wolves hunt as a pack). See docs/SURVIVAL_SPEC.md section 8 and docs/ARCHITECTURE.md section 11.
// No rendering.
namespace PolyBrick;

public static partial class life {
	public const ushort kNoSpecies = 0xFFFF;   // SpeciesIndex is a ushort

	// How an animal treats the player and other animals.
	public enum Temperament : byte {
		Skittish,     // runs from anything that might eat it
		Wary,         // keeps its distance from people; may watch from afar
		Defensive,    // peaceful, but fights back and guards its group
		Territorial,  // warns intruders off, then charges
		Predator,     // hunts other animals; dangerous when hungry or cornered
		Hostile,      // attacks people on sight
	}
	public static string temperamentId(Temperament t) => SpeciesL.kTemperaments[(int)t];
	public static bool temperamentFromId(string id, ref Temperament @out) {
		int i = SpeciesL.indexOf(SpeciesL.kTemperaments, id);
		if (i < 0) return false;
		@out = (Temperament)i;
		return true;
	}

	// Enemies come for you (or for anyone who comes too close); neutrals leave you alone unless you hurt them or their
	// young. The game names them apart, and harder difficulties bring more enemies.
	public enum Kind : byte { Neutral, Enemy }
	public static string kindId(Kind k) => SpeciesL.kKinds[(int)k];
	public static string kindName(Kind k) => SpeciesL.kKindNames[(int)k];  // "Neutral", "Enemy"
	public static bool kindFromId(string id, ref Kind @out) {
		int i = SpeciesL.indexOf(SpeciesL.kKinds, id);
		if (i < 0) return false;
		@out = (Kind)i;
		return true;
	}
	// The usual kind for a temperament, when the species file doesn't say.
	public static Kind defaultKind(Temperament t) =>
		t == Temperament.Predator || t == Temperament.Hostile || t == Temperament.Territorial ? Kind.Enemy : Kind.Neutral;

	// When it's up and about; the rest of the day it rests or sleeps.
	public enum Schedule : byte { Day, Night, Twilight, Always }
	public static string scheduleId(Schedule s) => SpeciesL.kSchedules[(int)s];
	public static bool scheduleFromId(string id, ref Schedule @out) {
		int i = SpeciesL.indexOf(SpeciesL.kSchedules, id);
		if (i < 0) return false;
		@out = (Schedule)i;
		return true;
	}

	// What it eats, which sets what it does when it has nothing else to do.
	public enum Diet : byte { Grazer, Browser, Omnivore, Carnivore }
	public static string dietId(Diet d) => SpeciesL.kDiets[(int)d];
	public static bool dietFromId(string id, ref Diet @out) {
		int i = SpeciesL.indexOf(SpeciesL.kDiets, id);
		if (i < 0) return false;
		@out = (Diet)i;
		return true;
	}

	public enum DamageType : byte { Blunt, Cut, Pierce, Bite, Claw, Sting }
	public static string damageTypeId(DamageType t) => SpeciesL.kDamage[(int)t];
	public static bool damageTypeFromId(string id, ref DamageType @out) {
		int i = SpeciesL.indexOf(SpeciesL.kDamage, id);
		if (i < 0) return false;
		@out = (DamageType)i;
		return true;
	}

	// How the blow is dealt: what the animal does with its body (and the renderer shows). A kicker turns its back on you
	// first and lashes out with its hind legs; a swiper rears and rakes a paw across; a gorer dips its tusks and throws
	// its head up; a pecker jabs with its beak; a buffeter (a swan, a goose) rears with its wings spread and beats with
	// them.
	public enum AttackStyle : byte { Bite, Swipe, Kick, Gore, Sting, Peck, Buffet }
	public static string attackStyleId(AttackStyle s) => SpeciesL.kStyles[(int)s];
	public static bool attackStyleFromId(string id, ref AttackStyle @out) {
		int i = SpeciesL.indexOf(SpeciesL.kStyles, id);
		if (i < 0) return false;
		@out = (AttackStyle)i;
		return true;
	}

	// Behaviours a species switches on (enum Trait). Each is code in Ecosystem.cs.
	public const uint kHerd = 1u << 0;        // lives in a group that follows a leader and flees together
	public const uint kPack = 1u << 1;        // hunts as a group, spreading round the prey
	public const uint kSentinel = 1u << 2;    // one of the group keeps watch with sharper senses
	public const uint kFreeze = 1u << 3;      // holds still when something comes near, bolts when it comes closer
	public const uint kZigzag = 1u << 4;      // flees in zig-zags
	public const uint kPounce = 1u << 5;      // leaps on small prey from a few metres
	public const uint kCharge = 1u << 6;      // charges in a straight line, then breaks off
	public const uint kRear = 1u << 7;        // rears up on its hind legs to warn
	public const uint kTrumpet = 1u << 8;     // raises its trunk and trumpets to warn
	public const uint kStalk = 1u << 9;       // creeps up on prey low and slow before the sprint
	public const uint kBurrow = 1u << 10;     // hides under the ground while it rests, bursts out when stepped near
	public const uint kAmbush = 1u << 11;     // waits motionless and lunges at whatever passes
	public const uint kVenom = 1u << 12;      // its attack poisons
	public const uint kBrowseTall = 1u << 13; // eats from the tops of trees
	public const uint kKick = 1u << 14;       // kicks out at whatever catches it
	public const uint kRoot = 1u << 15;       // digs for roots with its snout
	public const uint kForageBushes = 1u << 16; // seeks out berry bushes
	public const uint kCurious = 1u << 17;    // follows people at a distance
	public const uint kRoar = 1u << 18;       // roars to claim its ground
	public const uint kGuardYoung = 1u << 19; // the whole group defends its young
	public const uint kHibernate = 1u << 20;  // sleeps through the winter, hard to wake
	// Birds (0.21). A species with a flying speed (`fly`) takes to the air to flee, to travel and to roost.
	public const uint kSwim = 1u << 21;       // floats on water and paddles; rests and feeds there, out of reach of foxes
	public const uint kPerch = 1u << 22;      // lands in trees and on rooftops when it flees, and roosts there at night
	public const uint kSteal = 1u << 23;      // swoops on food in your hand and makes off with it (seagulls)
	public const uint kHiss = 1u << 24;       // hisses with its wings spread before it comes at you (geese, swans)
	public const uint kCrow = 1u << 25;       // the leader (a rooster) crows at dawn
	public const uint kFan = 1u << 26;        // the leader (a tom, a peacock) fans its tail and calls when you come near
	public const uint kMigrate = 1u << 27;    // gone in winter: it flew south
	public const uint kHonk = 1u << 28;       // tame: honks when an enemy comes near you
	public const uint kDabble = 1u << 29;     // feeds tail-up on the water
	public const uint kGuardNest = 1u << 30;  // comes at whoever takes eggs from a nest near it
	public const uint kMatriarch = 1u << 31;  // a herd's leader is female (elephants)
	public static bool traitFromId(string id, ref uint @out) {
		for (int i = 0; i < SpeciesL.kTraits.Length; ++i)
			if (id == SpeciesL.kTraits[i]) {
				@out = 1u << i;
				return true;
			}
		return false;
	}
	public static string traitId(uint t) {
		for (int i = 0; i < SpeciesL.kTraits.Length; ++i)
			if (t == 1u << i) return SpeciesL.kTraits[i];
		return "";
	}

	public struct Attack {
		public float damage = 0;           // per hit, to the player's health (0..100) or an animal's health
		public float reach = 1.0f;         // metres from the front of its body
		public float cooldown = 1.5f;      // seconds between attacks
		public float windup = 0.35f;       // seconds from the start of a swing to the hit (you can step back)
		public DamageType type = DamageType.Bite;
		public AttackStyle style = AttackStyle.Bite;
		public float venom = 0;            // extra damage dealt over the next few seconds
		public float knock = 0;            // metres per second the blow throws the victim back (the player: before armour and shield)
		public float toss = 0;             // ... and up
		public Attack() {}
	}

	public struct SpeciesDrop {
		public string item = "";           // an item id in data/survival/items.json
		public int min = 1, max = 1;
		public SpeciesDrop() {}
	}

	public sealed record class SpeciesDef : ICloneable<SpeciesDef> {
		public string id = "", name = "";
		public string model = "";          // rig file (art/creatures/models/<name>.rig.json), relative to the game root
		public float[] density = new float[world.kBiomeCount];  // animals per square kilometre, by biome
		public int groupMin = 1, groupMax = 1;
		public float width = 0.4f, height = 0.5f, length = 0.8f;  // metres: the body box (length along its facing)
		public float scaleMin = 0.9f, scaleMax = 1.1f;
		public float youngChance = 0;      // chance each non-leader in a group is young (smaller, weaker)
		public float health = 20;
		public float walk = 1.2f, run = 5.0f;  // metres per second
		public float fly = 0;              // metres per second in the air; 0: it can't fly
		public float cruise = 10;          // metres above the ground it flies at
		public float turn = 4.0f;          // radians per second
		public float stepHeight = 0.4f;    // metres it can step up without jumping
		public float sight = 20, hearing = 8;  // metres
		public float personalSpace = 0;    // defensive and territorial animals: how close is too close
		public Temperament temperament = Temperament.Skittish;
		public Schedule schedule = Schedule.Day;
		public Diet diet = Diet.Grazer;
		public uint traits = 0;
		public Attack attack = new Attack();
		public List<string> preyIds = new(), fearsIds = new();
		public List<ushort> prey = new(), fears = new();   // resolved after loading
		public float hungerHours = 0;      // predators: hours of game time from fed to hungry
		public List<SpeciesDrop> drops = new();
		public float butcherSeconds = 3;
		public float regrowDays = 2;       // a killed animal is replaced in its home region after this many game days
		public bool bleeds = true;         // false: dust and chips instead of blood
		public byte[] blood = { 170, 24, 30 };   // colour of its blood (insects' is greenish)
		public byte[] color = { 150, 120, 90 };  // main colour, for chips and icons
		public string warning = "";        // shown when it warns you ("The bear rears up and growls.")
		public Kind kind = Kind.Neutral;
		// Taming: feed it one of these from your hand this many times (rolled per animal) and it's yours.
		public List<string> tameFoods = new();  // item ids; empty: it can't be tamed
		public int tameMin = 0, tameMax = 0;
		public string lays = "";           // tame: the item (an egg) it lays once a day; empty: none
		// Livestock (0.22): young grow up over growDays; a tame adult female gives `milk` into a bucket once in
		// milk.days; `wool` comes off with shears every wool.days (the model's "wool" goes with it until it's grown back).
		public float growDays = 6;
		public struct Yield {
			public string item = "";       // empty: none
			public int count = 1;
			public float days = 1;
			public Yield() {}
		}
		public Yield milk = new Yield(), wool = new Yield();

		public bool has(uint t) => (traits & t) != 0;
		public bool enemy() => kind == Kind.Enemy;
		public bool tameable() => tameFoods.Count != 0 && tameMax > 0;
		public bool flies() => fly > 0;
		public bool eats(string item) => tameFoods.Contains(item);
		// Fights back, and so can defend you once tame.
		public bool fighter() => temperament != Temperament.Skittish && temperament != Temperament.Wary && attack.damage > 0;

		// A copy (C++ copies a SpeciesDef by value).
		SpeciesDef ICloneable<SpeciesDef>.Clone() {
			var d = this with { };
			d.density = (float[])density.Clone();
			d.preyIds = new List<string>(preyIds);
			d.fearsIds = new List<string>(fearsIds);
			d.prey = new List<ushort>(prey);
			d.fears = new List<ushort>(fears);
			d.drops = new List<SpeciesDrop>(drops);
			d.blood = (byte[])blood.Clone();
			d.color = (byte[])color.Clone();
			d.tameFoods = new List<string>(tameFoods);
			return d;
		}
	}

	public sealed class SpeciesLibrary {
		// Loads data/life/species.json.
		public bool load(string path, ref string errors) {
			var doc = new json.Document();
			if (!doc.loadFile(path, ref errors)) return false;
			json.Value root = doc.root();
			if (root.str("format") != "polybrick.species") {
				errors += path + ": not a species file\n";
				return false;
			}
			defs_.Clear();
			ids_.Clear();
			bool ok = true;
			string errs = errors;
			void bad(SpeciesDef d, string what) {
				errs += path + ": species " + d.id + ": " + what + "\n";
				ok = false;
			}
			foreach (json.Value v in root.get("species").items()) {
				var d = new SpeciesDef();
				d.id = v.str("id");
				d.name = v.str("name", d.id);
				d.model = v.str("model");
				if (G.empty(d.id)) {
					errs += path + ": a species has no id\n";
					ok = false;
					continue;
				}
				if (find(d.id) != kNoSpecies) bad(d, "listed twice");
				json.Value dens = v.get("density");
				foreach (string key in dens.keys()) {
					world.Biome b = default;
					if (!world.biomeFromId(key, ref b)) bad(d, "unknown biome '" + key + "'");
					else d.density[(int)b] = (float)dens.number(key, 0);
				}
				{
					json.Value g = v.get("group");
					if (g.isArray() && g.size() == 2) {
						d.groupMin = (int)G.max(1L, g.at(0).asInt(1));
						d.groupMax = (int)G.max((long)d.groupMin, g.at(1).asInt(1));
					}
				}
				{
					json.Value s = v.get("size");
					if (s.isArray() && s.size() == 3) {
						d.width = (float)s.at(0).asNumber(d.width);
						d.height = (float)s.at(1).asNumber(d.height);
						d.length = (float)s.at(2).asNumber(d.length);
					}
				}
				{
					json.Value s = v.get("scale");
					if (s.isArray() && s.size() == 2) {
						d.scaleMin = (float)s.at(0).asNumber(1);
						d.scaleMax = (float)s.at(1).asNumber(1);
					}
				}
				d.youngChance = (float)v.number("young", 0);
				d.health = (float)v.number("health", 20);
				json.Value sp = v.get("speed");
				d.walk = (float)sp.number("walk", d.walk);
				d.run = (float)sp.number("run", d.run);
				d.turn = (float)sp.number("turn", d.turn);
				d.fly = (float)sp.number("fly", 0);
				d.cruise = (float)v.number("cruise", d.cruise);
				d.stepHeight = (float)v.number("step", d.stepHeight);
				json.Value se = v.get("senses");
				d.sight = (float)se.number("sight", d.sight);
				d.hearing = (float)se.number("hearing", d.hearing);
				d.personalSpace = (float)v.number("personalSpace", 0);
				if (!temperamentFromId(v.str("temperament", "skittish"), ref d.temperament)) bad(d, "unknown temperament");
				if (!scheduleFromId(v.str("schedule", "day"), ref d.schedule)) bad(d, "unknown schedule");
				if (!dietFromId(v.str("diet", "grazer"), ref d.diet)) bad(d, "unknown diet");
				foreach (string t in SpeciesL.strings(v.get("traits"))) {
					uint tr = 0;
					if (!traitFromId(t, ref tr)) bad(d, "unknown trait '" + t + "'");
					else d.traits |= tr;
				}
				{
					json.Value a = v.get("attack");
					if (a.isObject()) {
						d.attack.damage = (float)a.number("damage", 0);
						d.attack.reach = (float)a.number("reach", 1);
						d.attack.cooldown = (float)a.number("cooldown", 1.5);
						d.attack.windup = (float)a.number("windup", 0.35);
						d.attack.venom = (float)a.number("venom", 0);
						if (!damageTypeFromId(a.str("type", "bite"), ref d.attack.type)) bad(d, "unknown attack type");
						// The style, when the file doesn't say: from the damage type and traits.
						DamageType t = d.attack.type;
						d.attack.style = t == DamageType.Claw ? AttackStyle.Swipe
						                 : t == DamageType.Sting ? AttackStyle.Sting
						                 : t == DamageType.Pierce ? AttackStyle.Gore
						                 : t == DamageType.Blunt && d.has(kKick) ? AttackStyle.Kick
						                 : t == DamageType.Blunt && d.has(kHiss) ? AttackStyle.Buffet
						                 : d.flies() ? AttackStyle.Peck
						                             : AttackStyle.Bite;
						if (a.get("style").isString() && !attackStyleFromId(a.str("style"), ref d.attack.style)) bad(d, "unknown attack style");
						d.attack.knock = (float)a.number("knock", 0);
						d.attack.toss = (float)a.number("toss", 0);
					}
				}
				d.preyIds = SpeciesL.strings(v.get("prey"));
				d.fearsIds = SpeciesL.strings(v.get("fears"));
				d.hungerHours = (float)v.number("hungerHours", 0);
				foreach (json.Value dr in v.get("drops").items()) {
					var x = new SpeciesDrop();
					x.item = dr.str("item");
					x.min = (int)dr.integer("min", 1);
					x.max = (int)G.max((long)x.min, dr.integer("max", x.min));
					d.drops.Add(x);
				}
				d.butcherSeconds = (float)v.number("butcherSeconds", 3);
				d.regrowDays = (float)v.number("regrowDays", 2);
				d.bleeds = v.get("bleeds").asBool(true);
				SpeciesL.rgb(v.get("blood"), d.blood);
				SpeciesL.rgb(v.get("color"), d.color);
				d.warning = v.str("warning");
				d.kind = defaultKind(d.temperament);
				{
					string k = v.str("kind");
					if (!G.empty(k) && !kindFromId(k, ref d.kind)) bad(d, "unknown kind '" + k + "' (enemy or neutral)");
				}
				{
					json.Value t = v.get("tame");
					if (t.isObject()) {
						d.tameFoods = SpeciesL.strings(t.get("foods"));
						json.Value f = t.get("feeds");
						if (f.isArray() && f.size() == 2) {
							d.tameMin = (int)G.max(1L, f.at(0).asInt(1));
							d.tameMax = (int)G.max((long)d.tameMin, f.at(1).asInt(1));
						} else {
							d.tameMin = d.tameMax = 3;
						}
						if (d.tameFoods.Count == 0) bad(d, "tame needs at least one food");
					}
				}
				d.lays = v.str("lays");
				if (!G.empty(d.lays) && !d.tameable()) bad(d, "lays an egg but can't be tamed");
				d.growDays = (float)v.number("growDays", 6);
				void yieldOf(string key, ref SpeciesDef.Yield y) {
					json.Value j = v.get(key);
					if (!j.isObject()) return;
					y.item = j.str("item");
					y.count = (int)G.max(1L, j.integer("count", 1));
					y.days = (float)j.number("days", 1);
					if (G.empty(y.item)) bad(d, key + " needs an item");
					if (y.days <= 0) bad(d, key + " needs days above 0");
					if (!d.tameable()) bad(d, "gives " + key + " but can't be tamed");
				}
				yieldOf("milk", ref d.milk);
				yieldOf("wool", ref d.wool);
				if (d.growDays <= 0) bad(d, "growDays must be above 0");
				if (d.fly < 0 || d.cruise <= 0) bad(d, "bad flying speed or height");
				if (d.health <= 0) bad(d, "health must be above 0");
				if (d.run < d.walk) bad(d, "runs slower than it walks");
				add(d);
			}
			errors = errs;
			return link(ref errors) && ok;
		}

		// Adds a species (tests build libraries by hand); call link() when done.
		public ushort add(SpeciesDef d) {
			ushort i = (ushort)defs_.Count;
			ids_[d.id] = i;
			defs_.Add(d.Clone());
			return i;
		}

		public bool link(ref string errors) {
			bool ok = true;
			foreach (SpeciesDef d in defs_) {
				d.prey.Clear();
				d.fears.Clear();
				foreach (string id in d.preyIds) {
					ushort s = find(id);
					if (s == kNoSpecies) {
						errors += "species " + d.id + ": unknown prey " + id + "\n";
						ok = false;
					} else {
						d.prey.Add(s);
					}
				}
				foreach (string id in d.fearsIds) {
					ushort s = find(id);
					if (s == kNoSpecies) {
						errors += "species " + d.id + ": unknown predator " + id + "\n";
						ok = false;
					} else {
						d.fears.Add(s);
					}
				}
			}
			return ok;
		}

		public IReadOnlyList<SpeciesDef> defs() => defs_;
		public SpeciesDef def(int i) => defs_[i];
		public ushort find(string id) => ids_.TryGetValue(id, out ushort i) ? i : kNoSpecies;
		public int size() => defs_.Count;

		readonly List<SpeciesDef> defs_ = new();
		readonly Dictionary<string, ushort> ids_ = new(StringComparer.Ordinal);
	}
}

// Species.cpp's file-local helpers.
static class SpeciesL {
	internal static int indexOf(string[] ids, string id) {
		for (int i = 0; i < ids.Length; ++i)
			if (id == ids[i]) return i;
		return -1;
	}

	internal static readonly string[] kTemperaments = { "skittish", "wary", "defensive", "territorial", "predator", "hostile" };
	internal static readonly string[] kKinds = { "neutral", "enemy" };
	internal static readonly string[] kKindNames = { "Neutral", "Enemy" };
	internal static readonly string[] kSchedules = { "day", "night", "twilight", "always" };
	internal static readonly string[] kDiets = { "grazer", "browser", "omnivore", "carnivore" };
	internal static readonly string[] kDamage = { "blunt", "cut", "pierce", "bite", "claw", "sting" };
	internal static readonly string[] kStyles = { "bite", "swipe", "kick", "gore", "sting", "peck", "buffet" };
	internal static readonly string[] kTraits = {
		"herd",  "pack",  "sentinel", "freeze", "zigzag", "pounce", "charge",
		"rear",  "trumpet", "stalk",  "burrow", "ambush", "venom",  "browse_tall",
		"kick",  "root",  "forage_bushes", "curious", "roar", "guard_young", "hibernate",
		"swim",  "perch", "steal", "hiss", "crow", "fan", "migrate", "honk", "dabble", "guard_nest",
		"matriarch"
	};

	internal static void rgb(json.Value v, byte[] @out) {
		if (!v.isArray() || v.size() != 3) return;
		for (int i = 0; i < 3; ++i) @out[i] = (byte)G.clamp(v.at(i).asInt(@out[i]), 0L, 255L);
	}

	internal static List<string> strings(json.Value v) {
		var @out = new List<string>();
		foreach (json.Value s in v.items()) @out.Add(s.asString());
		return @out;
	}
}
