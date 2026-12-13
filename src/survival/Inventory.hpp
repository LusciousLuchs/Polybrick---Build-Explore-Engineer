// What a player (or a station's output tray) holds: item stacks in slots, and a bin of construction parts.
#pragma once

#include <array>
#include <map>
#include <utility>
#include <vector>

#include "survival/Rules.hpp"

namespace pb::survival {

struct ItemStack {
  ItemIndex item = kNoItem;
  int count = 0;
  float durability = 0;  // tools: uses left
  bool empty() const { return item == kNoItem || count <= 0; }
};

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
  int add(ItemIndex item, int count, float durability = -1);
  // How many of `item` would fit.
  int room(ItemIndex item) const;
  // Takes exactly `count`, or nothing (returns false).
  bool remove(ItemIndex item, int count);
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
  int stackLimit(ItemIndex item) const { return rules_ ? rules_->item(item).stack : 50; }
  const Rules* rules_;
};

}  // namespace pb::survival
