// Player needs (health, hunger, thirst, stamina, warmth, and the four food groups of the diet) and the difficulty
// presets that set how hard they bite. The design goal (SURVIVAL_SPEC 11): needs push you to build infrastructure,
// without constantly interrupting building.
//
// Nutrition: hunger says how full you are; the diet says what you've been eating. Four food groups (protein, starch,
// fruit and greens, fat) each run down slowly. Keep them all up and you're well fed (you heal and recover faster);
// let one run low and it costs you (weak blows, no energy, no healing, the cold bites), and an empty one hurts.
// Eating the same food again and again fills you less each time (food fatigue), until you eat something else for a
// while. Together they stop any one food being enough.
// Port of src/survival/Needs.hpp/.cpp.
namespace PolyBrick;

public static partial class survival {
	public enum Difficulty { Relaxed, Normal, Demanding }
	public static string difficultyName(Difficulty d) => NeedsL.kNames[(int)d];
	public static string difficultyId(Difficulty d) => NeedsL.kIds[(int)d];
	public static bool difficultyFromId(string id, ref Difficulty @out) {
		for (int i = 0; i < 3; ++i)
			if (id == NeedsL.kIds[i]) {
				@out = (Difficulty)i;
				return true;
			}
		return false;
	}

	public struct DifficultyRules {
		public float hungerMinutes;    // real minutes from full to empty, at rest
		public float thirstMinutes;
		public float starveDamage;     // health per real minute while starving or parched
		public float coldDamage;       // health per real minute while freezing
		public float regenPerMinute;   // health regained per minute while fed, watered and warm
		public float toolWear;         // durability used per use
		public bool keepInventory;     // on death
		public float coldRate;         // how fast warmth falls per degree below comfortable, per minute
		public float creatureDamage;   // multiplies what animals' attacks do to you
		public float creatureHealth;   // multiplies every wild animal's health
		public float enemySpawns;      // multiplies how many enemies live in a region
		public float dietMinutes;      // real minutes for a food group to run from full to empty, at rest
		public float sameFood;         // how much less each meal of the same food fills you (0.2: 100%, 80%, 60%, ...)
		public float dietDamage;       // health per real minute for each empty food group
		public DifficultyRules(float hungerMinutes, float thirstMinutes, float starveDamage, float coldDamage, float regenPerMinute,
		                       float toolWear, bool keepInventory, float coldRate, float creatureDamage, float creatureHealth,
		                       float enemySpawns, float dietMinutes, float sameFood, float dietDamage) {
			this.hungerMinutes = hungerMinutes; this.thirstMinutes = thirstMinutes; this.starveDamage = starveDamage;
			this.coldDamage = coldDamage; this.regenPerMinute = regenPerMinute; this.toolWear = toolWear;
			this.keepInventory = keepInventory; this.coldRate = coldRate; this.creatureDamage = creatureDamage;
			this.creatureHealth = creatureHealth; this.enemySpawns = enemySpawns; this.dietMinutes = dietMinutes;
			this.sameFood = sameFood; this.dietDamage = dietDamage;
		}
	}
	public static DifficultyRules difficultyRules(Difficulty d) => NeedsL.kRules[(int)d];

	// ---- Nutrition ----
	public enum Nutrient : byte { Protein, Starch, Produce, Fat }
	public const int kNutrients = 4;
	public static string nutrientId(Nutrient n) => NeedsL.kNutrientIds[(int)n];      // "protein", "starch", "produce", "fat" (the keys in items.json)
	public static string nutrientName(Nutrient n) => NeedsL.kNutrientNames[(int)n];  // "Protein", "Starch", "Fruit & greens", "Fat"
	public static string nutrientShort(Nutrient n) => NeedsL.kNutrientShort[(int)n]; // "Protein", "Starch", "Greens", "Fat"
	public static bool nutrientFromId(string id, ref Nutrient @out) {
		for (int i = 0; i < kNutrients; ++i)
			if (id == NeedsL.kNutrientIds[i]) {
				@out = (Nutrient)i;
				return true;
			}
		return false;
	}

	// std::array<float, kNutrients>: four floats copied by value.
	public struct NutrientSet {
		float a0, a1, a2, a3;
		public NutrientSet(float a, float b, float c, float d) { a0 = a; a1 = b; a2 = c; a3 = d; }
		public float this[int i] {
			readonly get => i switch { 0 => a0, 1 => a1, 2 => a2, 3 => a3, _ => throw new IndexOutOfRangeException() };
			set {
				switch (i) {
					case 0: a0 = value; break;
					case 1: a1 = value; break;
					case 2: a2 = value; break;
					case 3: a3 = value; break;
					default: throw new IndexOutOfRangeException();
				}
			}
		}
		public float this[Nutrient n] { readonly get => this[(int)n]; set => this[(int)n] = value; }
		public readonly int Length => kNutrients;
	}

	public const float kDietLow = 25;   // below this a food group starts to cost you
	public const float kDietGood = 50;  // all at or above this: well fed

	public struct Needs {
		public float health = 100, hunger = 100, thirst = 100, stamina = 100;
		public float warmth = 100;     // 100 = comfortable; 0 = freezing
		public NutrientSet diet = new NutrientSet(70, 70, 70, 70);  // 0..100 per food group
		public Needs() {}
		public readonly bool alive() => health > 0;
		public float this[Nutrient n] { readonly get => diet[(int)n]; set => diet[(int)n] = value; }
	}

	// What the diet is doing to you right now.
	public sealed class DietState {
		public bool wellFed = false;            // every group at kDietGood or more
		public bool[] low = new bool[kNutrients], empty = new bool[kNutrients];
		public float strike = 1, work = 1;      // multiply blow damage and work speed (protein)
		public float stamina = 1;               // multiplies stamina recovery (starch; well fed)
		public float regen = 1;                 // multiplies health recovery (0 when fruit and greens are low)
		public float cold = 1;                  // multiplies how fast you chill (fat)
		public float hunger = 1;                // multiplies how fast hunger drains (well fed)
		public int lowCount() {
			int c = 0;
			foreach (bool b in low) c += b ? 1 : 0;
			return c;
		}
	}
	public static DietState dietState(Needs n) {
		var s = new DietState();
		s.wellFed = true;
		for (int i = 0; i < kNutrients; ++i) {
			s.low[i] = n.diet[i] < kDietLow;
			s.empty[i] = n.diet[i] <= 0;
			if (n.diet[i] < kDietGood) s.wellFed = false;
		}
		if (s.wellFed) {
			s.regen = 1.5f;
			s.stamina = 1.2f;
			s.hunger = 0.85f;
		}
		if (s.low[(int)Nutrient.Protein]) {
			s.strike = 0.75f;
			s.work = 0.8f;
		}
		if (s.low[(int)Nutrient.Starch]) s.stamina = 0.6f;
		if (s.low[(int)Nutrient.Produce]) s.regen = 0;
		if (s.low[(int)Nutrient.Fat]) s.cold = 1.4f;
		return s;
	}
	// What each low group does, for the interface ("Weak: your blows and work are slower").
	public static string dietLowEffect(Nutrient n) => NeedsL.kLowEffects[(int)n];
	public static string dietLowTag(Nutrient n) => NeedsL.kLowTags[(int)n];  // a short status: "Weak", "Low energy", "Run down", "Feeling the cold"

	// Food fatigue (FoodFatigue, a std::map<std::string, float>): how many recent meals of each food (by item id); it
	// fades with time. newMap<float>() makes one.
	// How much a food fills you now (1 = fully, down to 0.25), from how tired of it you are.
	public static float varietyFactor(float fatigue, Difficulty d) =>
		G.clamp(1.0f - difficultyRules(d).sameFood * G.max(0.0f, fatigue), 0.25f, 1.0f);
	// How much one meal adds to the fatigue: small snacks count for less than big meals.
	public static float mealWeight(float hunger) => G.clamp(hunger / 20.0f, 0.3f, 1.5f);
	public static void fadeFatigue(SortedDictionary<string, float> f, Difficulty d, float dt) {
		// Harder settings remember what you ate for longer.
		float minutes = NeedsL.kFatigueMinutes * (d == Difficulty.Relaxed ? 0.7f : d == Difficulty.Demanding ? 1.4f : 1.0f);
		float fade = dt / 60.0f / minutes;
		foreach (string k in new List<string>(f.Keys)) {
			float v = f[k] - fade;
			if (v <= 0) f.Remove(k);
			else f[k] = v;
		}
	}
	// Notes a meal of `foodId`. Fatigue stops growing a meal past the point where the food fills you least, so even a
	// food you've binged on comes back within the hour.
	public static void addMeal(SortedDictionary<string, float> f, string foodId, float hunger, Difficulty d) {
		float cap = 0.75f / difficultyRules(d).sameFood + 1.0f;
		f.TryGetValue(foodId, out float v);
		f[foodId] = G.min(cap, v + mealWeight(hunger));
	}

	// What the player is exposed to and doing this frame.
	public struct Exposure {
		public float airC = 15;        // air temperature where the player stands
		public float fireC = 0;        // extra warmth from lit fires nearby
		public bool sprinting = false;
		public bool working = false;   // harvesting, digging, crafting by hand
		public bool swimming = false;
		public float clothingC = 0;    // what you wear keeps you this much warmer
		public float load = 0;         // weight worn: you tire sooner and get your breath back slower
		public bool blocking = false;  // holding a shield up: stamina comes back slowly
		public bool sick = false;      // food poisoning: hunger and thirst drain twice as fast, stamina comes back at half speed
		public float tipsy = 0;        // drink: 0..100; feels warmer (kTipsyWarmC at 100), works slower
		public Exposure() {}
	}
	public const float kTipsyWarmC = 4;      // how much warmer you feel at tipsy 100
	public const float kTipsyWork = 0.3f;    // how much slower you work at tipsy 100
	public const float kTipsyLow = 20;       // tipsy from here ...
	public const float kDrunk = 60;          // ... drunk from here
	public const float kTipsyFadeSeconds = 480;  // 100 tipsy fades in this long
	// How much slower work goes for this much tipsiness (1 = normal).
	public static float tipsyWork(float tipsy) => 1.0f - kTipsyWork * G.clamp(tipsy, 0.0f, 100.0f) / 100.0f;

	// Felt temperature: air plus nearby fires and what you wear, less a chill while wet.
	public static float feltTemperature(Exposure e) {
		// Wet clothes keep little warmth.
		return e.airC + e.fireC + e.clothingC * (e.swimming ? 0.3f : 1.0f) - (e.swimming ? 8.0f : 0.0f) +
		       kTipsyWarmC * G.clamp(e.tipsy, 0.0f, 100.0f) / 100.0f;
	}

	public static void updateNeeds(ref Needs n, Difficulty d, Exposure e, float dt) {
		if (!n.alive() || dt <= 0) return;
		DifficultyRules r = difficultyRules(d);
		float minutes = dt / 60.0f;
		float felt = feltTemperature(e);

		DietState diet = dietState(n);

		// Hunger and thirst: effort burns more; heat makes you thirsty. A good diet keeps you full longer.
		float effort = 1.0f + (e.sprinting ? 1.0f : 0.0f) + (e.working ? 0.5f : 0.0f) + (e.swimming ? 0.8f : 0.0f);
		float heat = felt > NeedsL.kHotC ? 1.0f + (felt - NeedsL.kHotC) * 0.08f : 1.0f;
		float sick = e.sick ? 2.0f : 1.0f;
		n.hunger = G.max(0.0f, n.hunger - 100.0f / r.hungerMinutes * effort * diet.hunger * sick * minutes);
		n.thirst = G.max(0.0f, n.thirst - 100.0f / r.thirstMinutes * effort * heat * sick * minutes);
		// The food groups run down too, more slowly, and faster when you work hard.
		for (int i = 0; i < kNutrients; ++i) n.diet[i] = G.max(0.0f, n.diet[i] - 100.0f / r.dietMinutes * effort * minutes);

		// Stamina: sprinting and swimming spend it; resting gets it back, slower when hungry, thirsty, cold or short of
		// starch.
		float burden = 1.0f + e.load * 0.03f;
		if (e.sprinting) n.stamina -= 12.0f * burden * dt;
		else if (e.swimming) n.stamina -= 3.0f * burden * dt;
		else {
			float regen = 18.0f * diet.stamina / (1.0f + e.load * 0.02f);
			if (e.blocking) regen *= 0.1f;  // holding a shield up is work: blocking a big animal wears you down
			if (n.hunger < 15 || n.thirst < 15) regen *= 0.4f;
			if (n.warmth < 30) regen *= 0.5f;
			if (e.sick) regen *= 0.5f;
			n.stamina += regen * dt * (e.working ? 0.5f : 1.0f);
		}
		n.stamina = G.clamp(n.stamina, 0.0f, 100.0f);

		// Warmth: falls in proportion to how cold it is (faster without fat); recovers when comfortable (fast by a fire).
		if (felt < NeedsL.kComfortC) n.warmth -= (NeedsL.kComfortC - felt) * r.coldRate * diet.cold * minutes;
		else n.warmth += (10.0f + (felt - NeedsL.kComfortC) * 1.5f) * minutes * (e.fireC > 0 ? 3.0f : 1.0f);
		n.warmth = G.clamp(n.warmth, 0.0f, 100.0f);

		// Health.
		float dmg = 0;
		if (n.hunger <= 0) dmg += r.starveDamage;
		if (n.thirst <= 0) dmg += r.starveDamage * 1.5f;
		if (n.warmth <= 0) dmg += r.coldDamage;
		foreach (bool empty in diet.empty) dmg += empty ? r.dietDamage : 0.0f;
		if (dmg > 0) n.health -= dmg * minutes;
		else if (n.hunger > 40 && n.thirst > 40 && n.warmth > 40) n.health += r.regenPerMinute * diet.regen * minutes;
		n.health = G.clamp(n.health, 0.0f, 100.0f);
	}
}

static class NeedsL {
	public static readonly survival.DifficultyRules[] kRules = {
		// hunger thirst starve cold  regen wear keep  coldRate creatureDamage creatureHealth enemySpawns
		//   dietMinutes sameFood dietDamage
		// Relaxed: needs are a gentle nudge; animals bite softly; an empty food group only slows you.
		new(150, 100, 2.0f, 1.5f, 6.0f, 0.5f, true, 0.8f, 0.5f, 1.0f, 1.0f, 300, 0.12f, 0.0f),
		new(80, 55, 5.0f, 4.0f, 3.0f, 1.0f, true, 1.5f, 1.0f, 1.0f, 1.0f, 160, 0.2f, 1.0f),  // Normal
		// Demanding: lose your pack on death; animals take half again as many blows, and twice the enemies roam.
		new(45, 30, 10.0f, 8.0f, 1.5f, 1.5f, false, 2.5f, 1.0f, 1.5f, 2.0f, 100, 0.25f, 2.0f),
	};
	public static readonly string[] kNames = { "Relaxed", "Normal", "Demanding" };
	public static readonly string[] kIds = { "relaxed", "normal", "demanding" };
	public static readonly string[] kNutrientIds = { "protein", "starch", "produce", "fat" };
	public static readonly string[] kNutrientNames = { "Protein", "Starch", "Fruit & greens", "Fat" };
	public static readonly string[] kNutrientShort = { "Protein", "Starch", "Greens", "Fat" };
	public static readonly string[] kLowTags = { "Weak", "Low energy", "Run down", "Feeling the cold" };
	public static readonly string[] kLowEffects = {
		"Weak: your blows land softer and work goes slower. Eat meat, nuts or mushrooms.",
		"Low energy: stamina comes back slowly. Eat bread, roots or grain.",
		"Run down: you don't heal. Eat berries, greens, cactus or coconut.",
		"Feeling the cold: you chill faster. Eat nuts, coconut or cooked meat.",
	};
	public const float kFatigueMinutes = 12;  // real minutes for one meal's worth of fatigue to fade (Normal)
	public const float kComfortC = 12;   // felt temperature at or above which you warm back up
	public const float kHotC = 32;       // above this you sweat: thirst drains faster
}
