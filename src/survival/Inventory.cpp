#include "survival/Inventory.hpp"

#include <algorithm>

namespace pb::survival {

namespace {
int limitOf(const Rules* rules, ItemIndex item) { return rules ? rules->item(item).stack : 50; }
}  // namespace

int roomInStacks(std::span<const ItemStack> slots, const Rules* rules, ItemIndex item) {
  const int lim = limitOf(rules, item);
  int n = 0;
  for (const ItemStack& s : slots) {
    if (s.empty()) n += lim;
    else if (s.item == item) n += std::max(0, lim - s.count);
  }
  return n;
}

int addToStacks(std::span<ItemStack> slots, const Rules* rules, ItemIndex item, int count, float durability, float fresh) {
  if (item == kNoItem || count <= 0) return 0;
  const int lim = limitOf(rules, item);
  const bool tool = rules && rules->item(item).maxDurability() > 0;
  if (durability < 0) durability = tool ? rules->item(item).maxDurability() : 0;
  fresh = std::clamp(fresh, 0.0f, 1.0f);
  // Top up partial stacks first (tools stack only when their item says so: javelins), then fill empty slots.
  if (!tool || lim > 1)
    for (ItemStack& s : slots)
      if (count > 0 && s.item == item && s.count > 0 && s.count < lim) {
        const int n = std::min(count, lim - s.count);
        s.fresh = (s.fresh * float(s.count) + fresh * float(n)) / float(s.count + n);
        s.count += n;
        count -= n;
      }
  for (ItemStack& s : slots)
    if (count > 0 && s.empty()) {
      const int n = std::min(count, lim);
      s = {item, n, durability, fresh};
      count -= n;
    }
  return count;
}

void moveStack(ItemStack& f, ItemStack& t, const Rules* rules) {
  if (&f == &t) return;
  if (!f.empty() && !t.empty() && f.item == t.item && !(rules && rules->item(f.item).isTool)) {
    const int n = std::min(f.count, limitOf(rules, f.item) - t.count);
    if (n <= 0) return;
    t.fresh = (t.fresh * float(t.count) + f.fresh * float(n)) / float(t.count + n);
    t.count += n;
    f.count -= n;
    if (f.count <= 0) f = {};
    return;
  }
  std::swap(f, t);
}

int Inventory::count(ItemIndex item) const {
  int n = 0;
  for (const ItemStack& s : slots)
    if (s.item == item) n += s.count;
  return n;
}

bool Inventory::remove(ItemIndex item, int count, float* fresh) {
  if (fresh) *fresh = 1;
  if (count <= 0) return true;
  if (this->count(item) < count) return false;
  // Take from the back (the pack) before the hotbar, so the hotbar keeps what's in hand.
  const int total = count;
  float sum = 0;
  for (int i = kSlots - 1; i >= 0 && count > 0; --i) {
    ItemStack& s = slots[std::size_t(i)];
    if (s.item != item) continue;
    const int n = std::min(count, s.count);
    sum += s.fresh * float(n);
    s.count -= n;
    count -= n;
    if (s.count <= 0) s = {};
  }
  if (fresh) *fresh = sum / float(total);
  return true;
}

int Inventory::bestTool(const std::string& kind) const {
  if (!rules_) return -1;
  int best = -1;
  for (int i = 0; i < kSlots; ++i) {
    const ItemStack& s = slots[std::size_t(i)];
    if (s.empty()) continue;
    const ItemDef& d = rules_->item(s.item);
    if (!d.isTool || d.tool.kind != kind) continue;
    if (best < 0) {
      best = i;
      continue;
    }
    const ToolInfo& b = rules_->item(slots[std::size_t(best)].item).tool;
    if (d.tool.tier > b.tier || (d.tool.tier == b.tier && d.tool.speed > b.speed)) best = i;
  }
  return best;
}

bool Inventory::wear(int slot, float uses) {
  if (slot < 0 || slot >= kSlots) return false;
  ItemStack& s = slots[std::size_t(slot)];
  if (s.empty()) return false;
  s.durability -= uses;
  if (s.durability <= 0) {
    // A stack of tools (javelins) loses one, and the next is fresh.
    if (s.count > 1 && rules_) {
      s.count -= 1;
      s.durability = float(rules_->item(s.item).tool.durability);
      return true;
    }
    s = {};
    return true;
  }
  return false;
}

void Inventory::swap(int a, int b) {
  if (a < 0 || b < 0 || a >= kSlots || b >= kSlots) return;
  std::swap(slots[std::size_t(a)], slots[std::size_t(b)]);
}

void Inventory::move(int from, int to) {
  if (from < 0 || to < 0 || from >= kSlots || to >= kSlots || from == to) return;
  moveStack(slots[std::size_t(from)], slots[std::size_t(to)], rules_);
}

int Inventory::partCount(PartIndex p, MaterialIndex m) const {
  auto it = parts.find({p, m});
  return it == parts.end() ? 0 : it->second;
}

bool Inventory::removePart(PartIndex p, MaterialIndex m, int count) {
  auto it = parts.find({p, m});
  if (it == parts.end() || it->second < count) return false;
  it->second -= count;
  if (it->second == 0) parts.erase(it);
  return true;
}

int Inventory::totalParts() const {
  int n = 0;
  for (auto& [k, c] : parts) n += c;
  return n;
}

bool Inventory::emptyAll() const {
  for (const ItemStack& s : slots)
    if (!s.empty()) return false;
  return parts.empty();
}

void Inventory::clear() {
  slots = {};
  parts.clear();
}

}  // namespace pb::survival
