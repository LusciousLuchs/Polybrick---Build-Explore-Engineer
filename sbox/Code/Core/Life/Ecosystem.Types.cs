// src/life/Ecosystem.hpp: the types. The animals of a world: where they spawn, what each one is doing, and fights between
// them and with the player.
//
// Spawning is by region (64 m squares). When the player comes near a region its animals appear: how many of each
// species is a pure function of the world seed, the region and its biomes, less the ones killed there that haven't
// been replaced yet (each comes back after its species' regrowDays). When the player goes far away the region's
// animals are put away again; only the kills are saved. So a region you hunt out stays empty for a while, and the
// world doesn't fill up with animals no one can see.
//
// Each animal thinks a few times a second: it senses the player and other animals, picks what to do (graze, rest,
// flee, stalk, warn, charge, ...) from its species' temperament, schedule and traits, and steers over the ground the
// Habitat describes. Animals far from the player think less often (docs/ARCHITECTURE.md section 10).
//
// Taming: an animal whose species has a "tame" entry comes up to a player holding one of its foods (enemies only if
// the player crouches), and takes it from their hand. After a few feeds it's the player's: it follows them, rests
// where they tell it to stay, fights for them if it fights at all, is never put away with its region, and is saved
// with the world. Its home region gets a replacement after the species' regrowDays, as if it had been hunted.
//
// Birds (0.21): a species with a flying speed takes to the air to flee (up and away to a spot well off, or a tree if it
// perches), to travel (the flock in a V behind its leader) and to roost at night; one that swims floats on the water,
// where no fox can follow. A seagull swoops on food in your hand; geese and swans hiss and beat with their wings, and
// come at whoever robs a nest near them; tame hens, ducks and geese lay an egg a day.
//
// No rendering and no input. Units are metres; yaw 0 faces +Z, and forward is (sin yaw, 0, cos yaw).
namespace PolyBrick;

public static partial class life {
	public const uint kPlayer = 0xFFFFFFFFu;  // "the player", where a creature id is expected
	public const double kRegionM = 64.0;

	// What an animal is doing. Saved nowhere; the renderer animates from it.
	public enum Mode : byte {
		Idle, Wander, Follow, Graze, Browse, Forage, Rest, Sleep,
		Alert, Freeze, Flee, Warn, Stalk, Chase, Charge, Attack, Retreat, Eat, Burrowed, Ambush,
		Fly,    // a bird on the wing, on its way to `dest` (or in its flock's V)
		Perch,  // a bird sitting in a tree or on a roof
		Dead
	}
	public static string modeName(Mode m) => EcoL.kModeNames[(int)m];

	// A class, not a struct: the ecosystem hands out the animals themselves (C++ gives pointers into its vector).
	public sealed record class Creature : ICloneable<Creature> {
		public uint id = 0;
		public ushort species = 0;
		public ulong home = 0;           // region key it spawned in
		public uint group = 0;           // herd or pack (0: alone)
		public bool leader = false, young = false;
		public DVec3 pos;                // feet, metres
		public float yaw = 0;
		public float speed = 0;          // current speed over the ground, m/s
		public float scale = 1;
		public float health = 1, maxHealth = 1;
		public Mode mode = Mode.Idle;
		public float modeTime = 0;       // seconds in this mode
		public float think = 0;          // seconds until it next decides
		public float hold = 0;           // seconds left of a calm activity (grazing, resting, ...)
		public uint target = 0;          // a creature id, kPlayer, or 0
		public DVec3 goal;               // where it's heading
		public float cooldown = 0;       // until it can attack again
		public float windup = -1;        // >= 0: an attack is swinging, this many seconds in
		public float struck = 99;        // seconds since its last blow landed (or missed); the renderer follows through
		public byte strikes = 0;         // blows so far (a swiper alternates paws)
		public float anger = 0;          // seconds it stays after whoever hurt it
		public uint angerAt = 0;         // who hurt it
		public float hunger = 0;         // 0 fed .. 1 starving (predators)
		public float gait = 0;           // walk cycle phase, radians
		public float hurt = 0;           // seconds of hurt flash left
		public float stunned = 0;        // seconds left reeling from a heavy blow: it can't move or attack
		public float deadTime = 0;       // seconds since it died
		public float warned = 0;         // seconds since it last warned the player (for messages)
		public float zig = 0;            // zig-zag phase
		public int avoid = 1;            // which way it turns round obstacles
		public ulong rng = 0;
		// Taming
		public bool tame = false;        // the player's
		public bool prowler = false;     // one of the night's extra enemies: it slips away by day
		public bool stay = false;        // tame: told to stay at stayAt
		public bool lured = false;       // wild: coming for the food in the player's hand
		public int fed = 0, feedsNeeded = 0;  // wild: feeds so far, and how many it takes (0: not rolled yet)
		public string name = "";         // tame: what the player calls it
		public DVec3 stayAt;
		// Birds
		public bool flying = false;      // in the air (pos is where it is, not the ground under it)
		public bool perched = false;     // sitting in a tree or on a roof (pos is the perch)
		public bool perchDest = false;   // dest is a perch
		public bool swimming = false;    // afloat (pos.y is the water's surface)
		public DVec3 dest;               // where a flight ends
		public float vy = 0;             // climb rate, metres per second
		public float flap = 0;           // wingbeat phase, radians
		public float glide = 0;          // 0 flapping .. 1 gliding
		public int eggs = 0;             // tame: eggs laid and not yet collected
		public double laid = -1;         // tame: when it last laid (world seconds; -1 never)
		public long crowed = -1;         // the morning (Clock.night) it last crowed
		// Livestock
		public bool female = false;      // rolled at birth; a herd's leader is male (female with the matriarch trait)
		public float grow = 1;           // young: 0 newborn .. 1 grown (then it's an adult)
		public float adultScale = 1;     // the size it grows to
		public double milked = -1;       // tame: when it was last milked (world seconds; -1 never)
		public double shornAt = -1;      // tame: when it was last shorn (-1 never)
		public bool shorn = false;       // its wool is off (the model's "wool" isn't drawn)

		public bool alive() => mode != Mode.Dead;
		Creature ICloneable<Creature>.Clone() => this with { };
	}

	// What the world looks like to an animal. The survival world implements it over its terrain, builds and features;
	// tests use a flat field.
	public abstract class Habitat {
		public abstract double groundY(double x, double z);      // top of the ground, metres
		public abstract bool water(double x, double z);          // the ground there is under water
		public virtual double waterY(double x, double z) => groundY(x, z);  // the water's surface where water() is true
		public abstract world.Biome biome(double x, double z);
		public abstract bool blocked(DVec3 lo, DVec3 hi);        // builds, workstations, tree trunks, boulders
		// Food that stands somewhere: berry bushes (forage) and tall trees (browse). Nearest within `radius`.
		public enum Food { Bush, TallTree }
		public virtual bool findFood(Food f, DVec3 near, double radius, ref DVec3 at) => false;
		// Somewhere a bird can perch, well off the ground: the top of a tree, the roof of a build. Nearest within `radius`.
		public virtual bool findPerch(DVec3 near, double radius, ref DVec3 at) => false;
	}

	// The player as animals see them.
	public struct Observer {
		public DVec3 pos;
		public bool present = false;     // alive and in the world
		public bool sprinting = false;   // louder
		public bool sneaking = false;    // quieter (crouched)
		public string held = "";         // item id in their hand: animals that eat it come closer
		public bool heldFood = false;    // what's in their hand is food: a seagull would steal it
		public Observer() {}
	}

	public struct Clock {
		public double time = 0;          // seconds since the world began
		public double daySeconds = 1440;
		public float timeOfDay = 0.5f;   // 0..1, 0.5 noon
		// Sine of the sun's height now and at today's noon (survival::skyAt). When left out, worked out from the time of
		// day as if the sun stood overhead at noon on an even day.
		public float sunHeight = -2;
		public float sunNoon = 0;
		public byte season = 255;        // 0 spring .. 3 winter (survival::Season); 255: not known
		public Clock() {}
		public bool winter() => season == 3;
		public float sun() {
			if (sunHeight >= -1.5f) return sunHeight;
			return (float)G.sin(2 * EcoL.kPi * ((double)timeOfDay - 0.25));
		}
		public float noon() => sunNoon > 0 ? sunNoon : 1.0f;
		public bool daylight() => sun() > -0.08f;  // up and about by day: from just before sunrise to just after sunset
		// Changes at noon, so an evening and the morning after are the same night.
		public long night() => daySeconds > 0 ? (long)G.floor(time / daySeconds + 0.5) : 0;
	}

	// A hit: for effects (blood, chips, sounds) and for hurting the player.
	public struct HitEvent {
		public DVec3 point, dir;         // where, and which way the blow went
		public float damage = 0;
		public DamageType type = DamageType.Blunt;
		public uint attacker = 0, victim = 0;  // creature ids or kPlayer
		public ushort victimSpecies = kNoSpecies;  // kNoSpecies when the player was hit
		public float venom = 0;          // poison the victim takes over the next seconds
		public bool killed = false;
		public bool blocked = false;     // the player took it on a shield
		public float armour = 0;         // damage the player's armour took away
		public DVec3 knock;              // metres per second the blow throws the victim (the player: what's left after the
		                                 // shield and armour); y is up
		public HitEvent() {}
	}

	public struct Notice {
		public uint creature = 0;
		public string text = "";
		public bool always = false;      // show it however far away (your animal died)
		public Notice() {}
		public Notice(uint creature, string text, bool always) { this.creature = creature; this.text = text; this.always = always; }
	}

	// What feeding an animal from your hand did.
	public enum Feed : byte {
		Nothing,    // nothing alive there
		CantTame,   // it doesn't take food from people
		WrongFood,  // it doesn't eat that
		Scared,     // it's running from you
		Angry,      // it's after you
		Fed,        // one step closer to tame
		Tamed,      // it's yours
		Healed,     // your own animal, hurt: it gets better
		Full,       // your own animal, not hurt
	}
	public struct FeedResult {
		public Feed what = Feed.Nothing;
		public int fed = 0, needed = 0;
		public FeedResult() {}
	}
}
