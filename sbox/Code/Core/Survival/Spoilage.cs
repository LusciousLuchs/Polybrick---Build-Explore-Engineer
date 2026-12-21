// Food spoilage (docs/FARMING_PLAN.md section 2). Every stack of perishable food has a freshness from 1 (fresh) to 0
// (rotten). An item's shelf life is how many game days it lasts at 20 C; every 10 C warmer doubles how fast it goes
// off and every 10 C cooler halves it, and frozen food (below 0 C) keeps twenty times longer than at 0 C. Rotten food
// turns into rot. Pure functions: the world decides where food is and how warm it is there.
// Port of src/survival/Spoilage.hpp/.cpp.
namespace PolyBrick;

public static partial class survival {
	// The new-world setting: how fast food spoils (Off for players who don't want to think about it).
	public enum Spoilage : byte { Off, Slow, Normal, Fast }
	public static string spoilageName(Spoilage s) {   // "Off", "Slow", "Normal", "Fast"
		switch (s) {
			case Spoilage.Off: return "Off";
			case Spoilage.Slow: return "Slow";
			case Spoilage.Normal: return "Normal";
			case Spoilage.Fast: return "Fast";
		}
		return "Normal";
	}
	public static string spoilageId(Spoilage s) {     // "off", "slow", "normal", "fast"
		switch (s) {
			case Spoilage.Off: return "off";
			case Spoilage.Slow: return "slow";
			case Spoilage.Normal: return "normal";
			case Spoilage.Fast: return "fast";
		}
		return "normal";
	}
	public static bool spoilageFromId(string id, ref Spoilage @out) {
		foreach (Spoilage s in new[] { Spoilage.Off, Spoilage.Slow, Spoilage.Normal, Spoilage.Fast })
			if (id == spoilageId(s)) {
				@out = s;
				return true;
			}
		return false;
	}
	public static float spoilageScale(Spoilage s) {        // 0, 0.5, 1, 1.5
		switch (s) {
			case Spoilage.Off: return 0;
			case Spoilage.Slow: return 0.5f;
			case Spoilage.Normal: return 1;
			case Spoilage.Fast: return 1.5f;
		}
		return 1;
	}
	public static Spoilage defaultSpoilage(Difficulty d) => d == Difficulty.Relaxed ? Spoilage.Slow : Spoilage.Normal;  // Slow on Relaxed, Normal otherwise

	public enum FreshStage : byte { Fresh, Stale, Spoiled, Rotten }
	public const float kStaleBelow = 0.5f, kSpoiledBelow = 0.2f;
	public static FreshStage freshStage(float f) {
		if (f <= 0) return FreshStage.Rotten;
		if (f < kSpoiledBelow) return FreshStage.Spoiled;
		if (f < kStaleBelow) return FreshStage.Stale;
		return FreshStage.Fresh;
	}
	public static string freshStageName(FreshStage s) {  // "Fresh", "Stale", "Spoiled", "Rotten"
		switch (s) {
			case FreshStage.Fresh: return "Fresh";
			case FreshStage.Stale: return "Stale";
			case FreshStage.Spoiled: return "Spoiled";
			case FreshStage.Rotten: return "Rotten";
		}
		return "Fresh";
	}
	// How much of its value food gives you at a stage: 1, 0.7, 0.4, 0.
	public static float freshValue(FreshStage s) {
		switch (s) {
			case FreshStage.Fresh: return 1;
			case FreshStage.Stale: return 0.7f;
			case FreshStage.Spoiled: return 0.4f;
			case FreshStage.Rotten: return 0;
		}
		return 1;
	}
	// Chance that eating spoiled food gives you food poisoning (halved for cooked food).
	public const float kPoisonChance = 0.5f;
	// Food poisoning lasts this long (real seconds); you lose some of what you've eaten about this often.
	public const float kSickMinSeconds = 180, kSickMaxSeconds = 360, kSickRetchSeconds = 45;

	// How fast food spoils at a temperature, relative to 20 C.
	public static float spoilRate(float t) {
		// Twice as fast every 10 C warmer (food in the sun at 45 C goes off about six times as fast as at 20 C); frozen food
		// keeps twenty times longer than at 0 C.
		if (t < 0) return G.pow(2.0f, -2.0f) / 20.0f;
		return G.pow(2.0f, (G.min(t, 45.0f) - 20.0f) / 10.0f);
	}

	// An icebox with ice in it keeps food this cold, however warm it is outside.
	public const float kIceboxC = 2;

	// Where food is kept, for how fast it spoils there.
	public struct Keeping {
		public float tempC = 20;       // the temperature around it
		public float scale = 1;        // the world's Spoilage setting (spoilageScale)
		public float dryKeep = 1;      // a sealed jar: dry foods last this many times longer
		public float insulation = 0;   // an icebox: its ice melts this many times slower (0: not one)
		public bool iced = false;      // an icebox with ice in it: food keeps at kIceboxC
		public Keeping() {}
		public Keeping(float tempC, float scale = 1, float dryKeep = 1, float insulation = 0, bool iced = false) {
			this.tempC = tempC; this.scale = scale; this.dryKeep = dryKeep; this.insulation = insulation; this.iced = iced;
		}
		public readonly float foodC() => iced ? G.min(tempC, kIceboxC) : tempC;  // the temperature food is kept at
	}

	// Freshness a stack of `item` loses over `days` game days.
	public static float freshLoss(ItemDef item, Keeping k, double days) => (float)((double)SpoilageL.perDay(item, k) * G.max(0.0, days));
	// Game days until freshness falls from `fresh` to `to` (0: rotten); infinite if it doesn't spoil there.
	public static double daysUntil(ItemDef item, float fresh, float to, Keeping k) {
		float r = SpoilageL.perDay(item, k);
		if (r <= 0) return double.PositiveInfinity;
		return G.max(0.0, (double)(fresh - to) / (double)r);
	}

	// Melting: what a piece of ice or snow loses over `days` when `pieces` of it are kept together. A heap melts from its
	// surface, so n pieces together last n^(1/3) times as long as one alone; above freezing, the rate grows with how
	// warm it is, slowed by an icebox's insulation.
	public static float meltLoss(ItemDef item, Keeping k, double days, int pieces) =>
		(float)((double)SpoilageL.meltPerDay(item, k, pieces) * G.max(0.0, days));
	// How many pieces of melting things (ice, snow) the stacks hold.
	public static int meltingPieces(ItemStack[] stacks, Rules rules) {
		int n = 0;
		foreach (ItemStack s in stacks)
			if (!s.empty() && rules.item(s.item).melts()) n += s.count;
		return n;
	}

	// Ages stacks by `days` game days. Rotten stacks turn into rot (the item's rotsTo), count for count; melted ones are
	// gone. An icebox (k.insulation > 0) keeps its food cold while it holds ice (k.iced is worked out here). Returns how
	// many stacks of food rotted; `melted`, if given, counts the stacks that melted away.
	public static int spoilStacks(ItemStack[] stacks, Rules rules, Keeping k, double days) {
		int melted = 0;
		return spoilStacks(stacks, rules, k, days, ref melted);
	}
	public static int spoilStacks(ItemStack[] stacks, Rules rules, Keeping k, double days, ref int melted) {
		int rotted = 0;
		int pieces = meltingPieces(stacks, rules);
		if (k.insulation > 0) k.iced = pieces > 0;
		for (int i = 0; i < stacks.Length; ++i) {
			ref ItemStack s = ref stacks[i];
			if (s.empty()) continue;
			ItemDef d = rules.item(s.item);
			if (d.melts()) {
				s.fresh = G.clamp(s.fresh - meltLoss(d, k, days, pieces), 0.0f, 1.0f);
				if (s.fresh > 0) continue;
				++melted;
				s = new ItemStack();
				continue;
			}
			if (d.shelf <= 0) continue;
			s.fresh = G.clamp(s.fresh - freshLoss(d, k, days), 0.0f, 1.0f);
			if (s.fresh > 0) continue;
			++rotted;
			if (d.rotsTo != kNoItem) s = new ItemStack(d.rotsTo, s.count, 0, 1);
			else s = new ItemStack();
		}
		return rotted;
	}

	// How to say a stack's freshness where it's kept: "Fresh: stale in 3 days here", or for ice, "Melting: gone in 2 days
	// here" (with `pieces` of it kept together).
	public static string freshLabel(ItemDef item, float fresh, Keeping k, int pieces = 1) {
		if (item.melts()) {
			float r = SpoilageL.meltPerDay(item, k, pieces);
			if (r <= 0) return k.tempC <= 0 ? "Frozen solid (not melting here)" : "Not melting";
			double dd = (double)fresh / (double)r;
			if (dd >= 2) return sprintf("Melting: gone in %.0f days here", dd);
			if (dd >= 0.1) return sprintf("Melting: gone in %.1f days here", dd);
			return "Melting: nearly gone";
		}
		if (item.shelf <= 0) return "Keeps";
		FreshStage st = freshStage(fresh);
		// Time to the next stage: stale, spoiled, rotten.
		float next = st == FreshStage.Fresh ? kStaleBelow : st == FreshStage.Stale ? kSpoiledBelow : 0.0f;
		double d = daysUntil(item, fresh, next, k);
		string what = st == FreshStage.Fresh ? "stale" : st == FreshStage.Stale ? "spoiled" : "rotten";
		if (!double.IsFinite(d)) return sprintf("%s (not spoiling here)", freshStageName(st));
		if (d >= 2) return sprintf("%s: %s in %.0f days here", freshStageName(st), what, d);
		if (d >= 0.1) return sprintf("%s: %s in %.1f days here", freshStageName(st), what, d);
		return sprintf("%s: %s soon", freshStageName(st), what);
	}
}

file static class SpoilageL {
	public static float perDay(survival.ItemDef item, survival.Keeping k) {
		if (item.shelf <= 0 || k.scale <= 0) return 0;
		float keep = item.dry ? G.max(1.0f, k.dryKeep) : 1.0f;
		return survival.spoilRate(k.foodC()) * k.scale / (item.shelf * keep);
	}
	public static float meltPerDay(survival.ItemDef item, survival.Keeping k, int pieces) {
		// Melting is physics, not the Spoilage setting, but turning spoilage off turns it off too.
		if (item.melt <= 0 || k.scale <= 0 || k.tempC <= 0) return 0;
		return k.tempC / (item.melt * G.max(1.0f, k.insulation) * G.cbrt((float)G.max(1, pieces)));
	}
}
