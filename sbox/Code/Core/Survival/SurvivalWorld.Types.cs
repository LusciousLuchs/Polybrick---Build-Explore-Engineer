// src/survival/SurvivalWorld.hpp, the types round the world: the world's settings, an action's result, jobs, trays,
// workstations, skills, farm plots, the player, shots in flight and what the client reports each frame.
// Skills' functions are in src/survival/Farming.cpp, Tray's in SurvivalWorld.cpp.
namespace PolyBrick;

public static partial class survival {
	public const int kWorldFormatVersion = 1;

	public struct WorldInfo {
		public string name = "New world";
		public string created = "";       // ISO date, from the client
		public string game = "";          // game version that last saved it
		public world.WorldSettings gen = new world.WorldSettings();
		public Difficulty difficulty = Difficulty.Normal;
		public float dayMinutes = 20;     // real minutes per day
		public int seasonDays = 12;       // days per season (6, 12 or 24 in the menu); a year is four seasons
		public Spoilage spoilage = Spoilage.Normal;  // how fast food goes off (Slow by default on Relaxed)
		public WorldInfo() {}
	}

	public struct Result {
		public bool ok = false;
		public string message = "";       // why not, or what happened
		public Result() {}
		public Result(bool ok, string message) { this.ok = ok; this.message = message; }
		public static Result yes(string m = "") => new Result(true, m);
		public static Result no(string m) => new Result(false, m);
	}

	public struct Job {
		public ProcessIndex process = 0;
		public int batches = 1;           // left, including the one in progress
		public float progress = 0;        // seconds into the current batch
		public float fresh = 1;           // how fresh the food that went in was: what comes out is as fresh
		public Job() {}
	}

	// Finished goods waiting to be collected.
	public sealed record class Tray : ICloneable<Tray> {
		public SortedDictionary<ItemIndex, int> items = new();
		public SortedDictionary<ItemIndex, float> fresh = new();  // food's freshness, where it isn't 1
		public SortedDictionary<PartKey, int> parts = new();
		public bool empty() => items.Count == 0 && parts.Count == 0;
		// Freshness averages by count.
		public void add(ItemIndex item, int count, float f = 1) {
			if (item == kNoItem || count <= 0) return;
			items.TryGetValue(item, out int n);
			float old = freshOf(item);
			float now = (old * (float)n + G.clamp(f, 0.0f, 1.0f) * (float)count) / (float)(n + count);
			n += count;
			items[item] = n;
			if (now < 1) fresh[item] = now;
			else fresh.Remove(item);
		}
		public float freshOf(ItemIndex item) => fresh.TryGetValue(item, out float f) ? f : 1.0f;
		Tray ICloneable<Tray>.Clone() {
			var c = this with { };
			c.items = new SortedDictionary<ItemIndex, int>(items);
			c.fresh = new SortedDictionary<ItemIndex, float>(fresh);
			c.parts = new SortedDictionary<PartKey, int>(parts);
			return c;
		}
	}

	public sealed record class Station : ICloneable<Station> {
		public uint id = 0;
		public StationIndex def = 0;
		public uint vessel = 0;           // aboard this vessel (cell is then in its lattice's cells), or 0
		public world.CellPos cell;        // the footprint's lowest corner
		public int rot = 0;               // quarter turns
		public float fuel = 0;            // seconds left
		public bool lit = false;
		public List<Job> queue = new();
		public Tray output = new();
		public ItemStack[] items = new ItemStack[0];  // a container's slots (StationDef::slots)
		public double updated = 0;        // world time its food (and tray) last caught up on spoiling
		Station ICloneable<Station>.Clone() {
			var c = this with { };
			c.queue = copyList(queue);
			c.output = output.Clone();
			c.items = copyArr(items);
			return c;
		}
	}

	// ---- Skills ----
	// Five skills rise by doing (see docs/ARCHITECTURE.md): the level, 0..kSkillMax, is the square root of a tenth of the
	// experience, so the first levels come quickly and the last take long. What each changes is in SurvivalWorld.
	public enum Skill : byte { Mining, Farming, Husbandry, Crafting, Survival, Count }
	public const int kSkills = (int)Skill.Count;
	public const int kSkillMax = 10;

	// ---- Farming ----
	// A plot is 2 x 2 studs of earth a hoe has turned (its corner cell is even in x and z, so plots tile), with at most
	// one crop growing on it. A crop grows a share of the way to ripe each day the plot is wet and the day's mean
	// temperature suits it; it dies in a frost (unless it overwinters), after kDryDaysToDie days dry, or left standing
	// long after it ripened. Water within kPlotWaterCells of a low plot keeps it wet on its own; otherwise a pot of water
	// wets it for the crop's wetDays. Fertility (0..100) starts from the earth that was turned, drops with each harvest
	// (legumes give some back), halves growth and yield when low, and recovers slowly on a fallow plot.
	// A perennial (a berry bush, a vine, a fruit tree) grows the same way to grown, then stays: each of its fruit seasons,
	// on a wet day that's warm enough, it sets fruit (once a season at most), which hangs for kRotDays and then drops.
	// Picking takes the fruit and leaves the plant. Once grown it doesn't die of drought (it just won't set fruit dry),
	// but frost kills it like any crop. Apples need a freezing night between crops; a freezing night in the kBlossomDays
	// before a peach's or apricot's season takes that crop. A hoe grubs up a perennial that isn't in fruit.
	public sealed record class Plot : ICloneable<Plot> {
		public world.CellPos cell;        // the lowest x, z corner of its cells; y is the tilled cells' y
		public CropIndex crop = kNoCrop;
		public float growth = 0;          // 0..1 of the way to ripe
		public float water = 0;           // days of water left in the earth
		public int dryDays = 0;           // whole days the crop has stood dry
		public float fertility = 60;      // 0..100
		public int ripeDays = 0;          // days it has stood ripe
		public bool dead = false;         // killed by frost, drought or age: harvest it to clear the plot
		public bool nearWater = false;    // water close by keeps it wet
		public int day = 0;               // the last whole day it was brought up to (0-based day index)
		public bool perennial = false;    // (from the crop) stays after picking and bears in season
		public bool fruit = false;        // a perennial with fruit on it
		public int fruitedDay = -1;       // the day a perennial last set fruit (-1: never)
		public bool chilled = true;       // a perennial has had a freezing night since it last bore
		public int blightDay = -1;        // the day a late frost last took a perennial's blossom (-1: never)
		public bool bare() => crop == kNoCrop;
		public bool grown() => crop != kNoCrop && !dead && growth >= 1;
		public bool ripe() => grown() && (!perennial || fruit);  // something to reap or pick
		Plot ICloneable<Plot>.Clone() => this with { };
	}

	public sealed record class Player : ICloneable<Player> {
		public DVec3 pos;                 // metres, at the feet
		public float yaw = 0, pitch = 0;
		public DVec3 spawn;
		public Needs needs = new Needs();
		public Inventory inv = new Inventory();
		public int hotbar = 0;
		public List<Job> handQueue = new();
		public Tray handOutput = new();   // hand-made things that didn't fit in the pack
		public bool dead = false;
		public float poison = 0;          // health still to lose to venom
		public float swing = 0;           // seconds until you can strike again
		public float draw = -1;           // seconds a bow or sling has been drawn; below 0, not drawing
		public string killedBy = "";      // what killed you last ("a bear"), empty for hunger, cold, ...
		public SortedDictionary<string, float> fatigue = newMap<float>();  // recent meals by food: the same food again fills you less
		public ItemStack[] worn = arrayOf(kWornSlots, () => new ItemStack());  // shield, helmet, body armour (by WornSlot)
		public bool blocking = false;     // shield raised
		public DVec3 facing = new DVec3(0, 0, 1);  // where you look, for what a raised shield covers
		public float sick = 0;            // seconds of food poisoning left
		public float tipsy = 0;           // drink in you, 0..100: fades over kTipsyFadeSeconds
		public float retch = 0;           // seconds until you next lose some of what you've eaten
		public float[] skills = new float[kSkills];  // experience in each skill (by Skill)
		// C++ `player_ = Player{}`: the same object takes the other's values, so a reference to the world's player stays
		// good (the client and the tests hold one across startNew and load).
		public void assign(Player o) {
			Player c = o.Clone();
			pos = c.pos; yaw = c.yaw; pitch = c.pitch; spawn = c.spawn; needs = c.needs; inv = c.inv; hotbar = c.hotbar;
			handQueue = c.handQueue; handOutput = c.handOutput; dead = c.dead; poison = c.poison; swing = c.swing; draw = c.draw;
			killedBy = c.killedBy; fatigue = c.fatigue; worn = c.worn; blocking = c.blocking; facing = c.facing; sick = c.sick;
			tipsy = c.tipsy; retch = c.retch; skills = c.skills;
		}
		Player ICloneable<Player>.Clone() {
			var c = this with { };
			c.inv = inv.Clone();
			c.handQueue = copyList(handQueue);
			c.handOutput = handOutput.Clone();
			c.fatigue = copyMap(fatigue);
			c.worn = copyArr(worn);
			c.skills = copyArr(skills);
			return c;
		}
	}

	// An arrow or sling stone in flight, or lying where it came down.
	public sealed record class Projectile : ICloneable<Projectile> {
		public uint id = 0;
		public DVec3 pos, vel;            // metres, metres per second
		public ItemIndex ammo = kNoItem;
		public float damage = 0, stagger = 0;
		public life.DamageType type = life.DamageType.Pierce;
		public float age = 0;             // seconds since it was shot, or since it landed
		public bool landed = false;
		public bool keep = false;         // landed whole: walk over it to pick it up
		Projectile ICloneable<Projectile>.Clone() => this with { };
	}

	// What the client reports about the player each frame.
	public struct Activity {
		public bool sprinting = false, working = false, swimming = false, sneaking = false;
		public uint aboard = 0;           // the vessel the player is standing on, if any
		public Activity() {}
	}
}
