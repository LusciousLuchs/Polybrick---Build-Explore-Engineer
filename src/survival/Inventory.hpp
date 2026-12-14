// What a player (or a station's output tray) holds: item stacks in slots, and a bin of construction parts.
#pragma once

#include <array>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "survival/Rules.hpp"

namespace pb::survival {

struct ItemStack {
  ItemIndex item = kNoItem;
  int count = 0;
  float durability = 0;  // tools: uses left
  float fresh = 1;       // food: 1 fresh .. 0 rotten (survival/Spoilage.hpp); 1 for things that keep
  bool empty() const { return item == kNoItem || count <= 0; }
};

// Adds up to `count` of an item to a row of slots (a pack, a chest): tops up partial stacks first, then fills empty
// slots. Freshness is averaged by count where stacks merge. Returns how many did not fit. A tool gets full durability
// unless one is given.
int addToStacks(std::span<ItemStack> slots, const Rules* rules, ItemIndex item, int count, float durability = -1,
                float fresh = 1);
// How many of `item` would fit.
int roomInStacks(std::span<const ItemStack> slots, const Rules* rules, ItemIndex item);
// Moves stack `from` onto `to`, merging if they match (freshness averaged), or swaps them.
void moveStack(ItemStack& from, ItemStack& to, const Rules* rules);

using PartKey = std::pair<PartIndex, MaterialIndex>;

class Inventory {
 public:
  static constexpr int kSlots = 36;   // the first kHotbar are the hotbar
  static constexpr int kHotbar = 9;

  explicit Inventory(const Rules* rules = nullptr) : rules_(rules) {}
  void setRules(const Rules* r) { rules_ = r; }

  std::array<ItemStack, kSlots> slots{};
  std::map<PartKey, int> parts;  // ordered, so saves and lists are stable

  int count(ItemIndex item) const;
  // Adds up to `count`; returns how many did not fit. A tool gets full durability unless one is given.
  int add(ItemIndex item, int count, float durability = -1, float fresh = 1) {
    return addToStacks(slots, rules_, item, count, durability, fresh);
  }
  // How many of `item` would fit.
  int room(ItemIndex item) const { return roomInStacks(slots, rules_, item); }
  // Takes exactly `count`, or nothing (returns false). `fresh`, if given, gets the average freshness of what was taken.
  bool remove(ItemIndex item, int count, float* fresh = nullptr);
  // The best tool of a kind: highest tier, then fastest. -1 if none.
  int bestTool(const std::string& kind) const;
  // Wears the tool in `slot`; returns true if it broke (and is gone).
  bool wear(int slot, float uses);
  void swap(int a, int b);
  // Moves stack `from` onto `to` (merging if they match).
  void move(int from, int to);

  int partCount(PartIndex p, MaterialIndex m) const;
  void addPart(PartIndex p, MaterialIndex m, int count = 1) { parts[{p, m}] += count; }
  bool removePart(PartIndex p, MaterialIndex m, int count = 1);
  int totalParts() const;

  bool emptyAll() const;
  void clear();

 private:
  const Rules* rules_;
};

}  // namespace pb::survival
