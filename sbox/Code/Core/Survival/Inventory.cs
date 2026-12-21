// What a player (or a station's output tray) holds: item stacks in slots, and a bin of construction parts.
// Port of src/survival/Inventory.hpp/.cpp. A std::span<ItemStack> is an ItemStack[] here (the pack's slots, a
// container's slots).
namespace PolyBrick;

public static partial class survival {
	public struct ItemStack {
		public ItemIndex item = kNoItem;
		public int count = 0;
		public float durability = 0;  // tools: uses left
		public float fresh = 1;       // food: 1 fresh .. 0 rotten (survival/Spoilage.hpp); 1 for things that keep
		public ItemStack() {}
		public ItemStack(ItemIndex item, int count, float durability, float fresh) {
			this.item = item; this.count = count; this.durability = durability; this.fresh = fresh;
		}
		public readonly bool empty() => item == kNoItem || count <= 0;
	}

	// Adds up to `count` of an item to a row of slots (a pack, a chest): tops up partial stacks first, then fills empty
	// slots. Freshness is averaged by count where stacks merge. Returns how many did not fit. A tool gets full durability
	// unless one is given.
	public static int addToStacks(ItemStack[] slots, Rules rules, ItemIndex item, int count, float durability = -1, float fresh = 1) {
		if (item == kNoItem || count <= 0) return 0;
		int lim = InventoryL.limitOf(rules, item);
		bool tool = rules != null && rules.item(item).maxDurability() > 0;
		if (durability < 0) durability = tool ? rules.item(item).maxDurability() : 0;
		fresh = G.clamp(fresh, 0.0f, 1.0f);
		// Top up partial stacks first (tools stack only when their item says so: javelins), then fill empty slots.
		if (!tool || lim > 1)
			for (int i = 0; i < slots.Length; ++i) {
				ref ItemStack s = ref slots[i];
				if (count > 0 && s.item == item && s.count > 0 && s.count < lim) {
					int n = G.min(count, lim - s.count);
					s.fresh = (s.fresh * (float)s.count + fresh * (float)n) / (float)(s.count + n);
					s.count += n;
					count -= n;
				}
			}
		for (int i = 0; i < slots.Length; ++i) {
			ref ItemStack s = ref slots[i];
			if (count > 0 && s.empty()) {
				int n = G.min(count, lim);
				s = new ItemStack(item, n, durability, fresh);
				count -= n;
			}
		}
		return count;
	}
	// How many of `item` would fit.
	public static int roomInStacks(ItemStack[] slots, Rules rules, ItemIndex item) {
		int lim = InventoryL.limitOf(rules, item);
		int n = 0;
		foreach (ItemStack s in slots) {
			if (s.empty()) n += lim;
			else if (s.item == item) n += G.max(0, lim - s.count);
		}
		return n;
	}
	// Moves stack `from` onto `to`, merging if they match (freshness averaged), or swaps them. (The C++ takes the two
	// stacks by reference; here each is a row of slots and an index.)
	public static void moveStack(ItemStack[] fa, int fi, ItemStack[] ta, int ti, Rules rules) {
		if (ReferenceEquals(fa, ta) && fi == ti) return;
		ref ItemStack f = ref fa[fi];
		ref ItemStack t = ref ta[ti];
		if (!f.empty() && !t.empty() && f.item == t.item && !(rules != null && rules.item(f.item).isTool)) {
			int n = G.min(f.count, InventoryL.limitOf(rules, f.item) - t.count);
			if (n <= 0) return;
			t.fresh = (t.fresh * (float)t.count + f.fresh * (float)n) / (float)(t.count + n);
			t.count += n;
			f.count -= n;
			if (f.count <= 0) f = new ItemStack();
			return;
		}
		(f, t) = (t, f);
	}

	// std::pair<PartIndex, MaterialIndex>, ordered as the pair is.
	public readonly struct PartKey : IComparable<PartKey>, IEquatable<PartKey> {
		public readonly PartIndex first;
		public readonly MaterialIndex second;
		public PartKey(PartIndex first, MaterialIndex second) { this.first = first; this.second = second; }
		public int CompareTo(PartKey o) => first != o.first ? first.CompareTo(o.first) : second.CompareTo(o.second);
		public bool Equals(PartKey o) => first == o.first && second == o.second;
		public override bool Equals(object o) => o is PartKey k && Equals(k);
		public override int GetHashCode() => (int)(first * 31 + second);
	}

	public sealed record class Inventory : ICloneable<Inventory> {
		public const int kSlots = 36;   // the first kHotbar are the hotbar
		public const int kHotbar = 9;

		public Inventory(Rules rules = null) { rules_ = rules; }
		public void setRules(Rules r) { rules_ = r; }

		public ItemStack[] slots = arrayOf(kSlots, () => new ItemStack());
		public SortedDictionary<PartKey, int> parts = new();  // ordered, so saves and lists are stable

		Inventory ICloneable<Inventory>.Clone() {
			var c = this with { };
			c.slots = copyArr(slots);
			c.parts = new SortedDictionary<PartKey, int>(parts);
			return c;
		}

		public int count(ItemIndex item) {
			int n = 0;
			foreach (ItemStack s in slots)
				if (s.item == item) n += s.count;
			return n;
		}
		// Adds up to `count`; returns how many did not fit. A tool gets full durability unless one is given.
		public int add(ItemIndex item, int count, float durability = -1, float fresh = 1) =>
			addToStacks(slots, rules_, item, count, durability, fresh);
		// How many of `item` would fit.
		public int room(ItemIndex item) => roomInStacks(slots, rules_, item);
		// Takes exactly `count`, or nothing (returns false). `fresh`, if given, gets the average freshness of what was taken.
		public bool remove(ItemIndex item, int count) {
			float fresh = 0;
			return remove(item, count, ref fresh);
		}
		public bool remove(ItemIndex item, int count, ref float fresh) {
			fresh = 1;
			if (count <= 0) return true;
			if (this.count(item) < count) return false;
			// Take from the back (the pack) before the hotbar, so the hotbar keeps what's in hand.
			int total = count;
			float sum = 0;
			for (int i = kSlots - 1; i >= 0 && count > 0; --i) {
				ref ItemStack s = ref slots[i];
				if (s.item != item) continue;
				int n = G.min(count, s.count);
				sum += s.fresh * (float)n;
				s.count -= n;
				count -= n;
				if (s.count <= 0) s = new ItemStack();
			}
			fresh = sum / (float)total;
			return true;
		}
		// The best tool of a kind: highest tier, then fastest. -1 if none.
		public int bestTool(string kind) {
			if (rules_ == null) return -1;
			int best = -1;
			for (int i = 0; i < kSlots; ++i) {
				ItemStack s = slots[i];
				if (s.empty()) continue;
				ItemDef d = rules_.item(s.item);
				if (!d.isTool || d.tool.kind != kind) continue;
				if (best < 0) {
					best = i;
					continue;
				}
				ToolInfo b = rules_.item(slots[best].item).tool;
				if (d.tool.tier > b.tier || (d.tool.tier == b.tier && d.tool.speed > b.speed)) best = i;
			}
			return best;
		}
		// Wears the tool in `slot`; returns true if it broke (and is gone).
		public bool wear(int slot, float uses) {
			if (slot < 0 || slot >= kSlots) return false;
			ref ItemStack s = ref slots[slot];
			if (s.empty()) return false;
			s.durability -= uses;
			if (s.durability <= 0) {
				// A stack of tools (javelins) loses one, and the next is fresh.
				if (s.count > 1 && rules_ != null) {
					s.count -= 1;
					s.durability = (float)rules_.item(s.item).tool.durability;
					return true;
				}
				s = new ItemStack();
				return true;
			}
			return false;
		}
		public void swap(int a, int b) {
			if (a < 0 || b < 0 || a >= kSlots || b >= kSlots) return;
			(slots[a], slots[b]) = (slots[b], slots[a]);
		}
		// Moves stack `from` onto `to` (merging if they match).
		public void move(int from, int to) {
			if (from < 0 || to < 0 || from >= kSlots || to >= kSlots || from == to) return;
			moveStack(slots, from, slots, to, rules_);
		}

		public int partCount(PartIndex p, MaterialIndex m) => parts.TryGetValue(new PartKey(p, m), out int n) ? n : 0;
		public void addPart(PartIndex p, MaterialIndex m, int count = 1) {
			var k = new PartKey(p, m);
			parts.TryGetValue(k, out int n);
			parts[k] = n + count;
		}
		public bool removePart(PartIndex p, MaterialIndex m, int count = 1) {
			var k = new PartKey(p, m);
			if (!parts.TryGetValue(k, out int n) || n < count) return false;
			n -= count;
			if (n == 0) parts.Remove(k);
			else parts[k] = n;
			return true;
		}
		public int totalParts() {
			int n = 0;
			foreach (var kv in parts) n += kv.Value;
			return n;
		}

		public bool emptyAll() {
			foreach (ItemStack s in slots)
				if (!s.empty()) return false;
			return parts.Count == 0;
		}
		public void clear() {
			slots = arrayOf(kSlots, () => new ItemStack());
			parts.Clear();
		}

		Rules rules_;
	}
}

file static class InventoryL {
	public static int limitOf(survival.Rules rules, ItemIndex item) => rules != null ? rules.item(item).stack : 50;
}
