#include "survival/Spoilage.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace pb::survival {

const char* spoilageName(Spoilage s) {
  switch (s) {
    case Spoilage::Off: return "Off";
    case Spoilage::Slow: return "Slow";
    case Spoilage::Normal: return "Normal";
    case Spoilage::Fast: return "Fast";
  }
  return "Normal";
}

const char* spoilageId(Spoilage s) {
  switch (s) {
    case Spoilage::Off: return "off";
    case Spoilage::Slow: return "slow";
    case Spoilage::Normal: return "normal";
    case Spoilage::Fast: return "fast";
  }
  return "normal";
}

bool spoilageFromId(const std::string& id, Spoilage& out) {
  for (Spoilage s : {Spoilage::Off, Spoilage::Slow, Spoilage::Normal, Spoilage::Fast})
    if (id == spoilageId(s)) {
      out = s;
      return true;
    }
  return false;
}

float spoilageScale(Spoilage s) {
  switch (s) {
    case Spoilage::Off: return 0;
    case Spoilage::Slow: return 0.5f;
    case Spoilage::Normal: return 1;
    case Spoilage::Fast: return 1.5f;
  }
  return 1;
}

Spoilage defaultSpoilage(Difficulty d) { return d == Difficulty::Relaxed ? Spoilage::Slow : Spoilage::Normal; }

FreshStage freshStage(float f) {
  if (f <= 0) return FreshStage::Rotten;
  if (f < kSpoiledBelow) return FreshStage::Spoiled;
  if (f < kStaleBelow) return FreshStage::Stale;
  return FreshStage::Fresh;
}

const char* freshStageName(FreshStage s) {
  switch (s) {
    case FreshStage::Fresh: return "Fresh";
    case FreshStage::Stale: return "Stale";
    case FreshStage::Spoiled: return "Spoiled";
    case FreshStage::Rotten: return "Rotten";
  }
  return "Fresh";
}

float freshValue(FreshStage s) {
  switch (s) {
    case FreshStage::Fresh: return 1;
    case FreshStage::Stale: return 0.7f;
    case FreshStage::Spoiled: return 0.4f;
    case FreshStage::Rotten: return 0;
  }
  return 1;
}

float spoilRate(float t) {
  // Twice as fast every 10 C warmer (food in the sun at 45 C goes off about six times as fast as at 20 C); frozen food
  // keeps twenty times longer than at 0 C.
  if (t < 0) return std::pow(2.0f, -2.0f) / 20.0f;
  return std::pow(2.0f, (std::min(t, 45.0f) - 20.0f) / 10.0f);
}

float Keeping::foodC() const { return iced ? std::min(tempC, kIceboxC) : tempC; }

namespace {
float perDay(const ItemDef& item, const Keeping& k) {
  if (item.shelf <= 0 || k.scale <= 0) return 0;
  const float keep = item.dry ? std::max(1.0f, k.dryKeep) : 1.0f;
  return spoilRate(k.foodC()) * k.scale / (item.shelf * keep);
}

float meltPerDay(const ItemDef& item, const Keeping& k, int pieces) {
  // Melting is physics, not the Spoilage setting, but turning spoilage off turns it off too.
  if (item.melt <= 0 || k.scale <= 0 || k.tempC <= 0) return 0;
  return k.tempC / (item.melt * std::max(1.0f, k.insulation) * std::cbrt(float(std::max(1, pieces))));
}
}  // namespace

float meltLoss(const ItemDef& item, const Keeping& k, double days, int pieces) {
  return float(double(meltPerDay(item, k, pieces)) * std::max(0.0, days));
}

int meltingPieces(std::span<const ItemStack> stacks, const Rules& rules) {
  int n = 0;
  for (const ItemStack& s : stacks)
    if (!s.empty() && rules.item(s.item).melts()) n += s.count;
  return n;
}

float freshLoss(const ItemDef& item, const Keeping& k, double days) {
  return float(double(perDay(item, k)) * std::max(0.0, days));
}

double daysUntil(const ItemDef& item, float fresh, float to, const Keeping& k) {
  const float r = perDay(item, k);
  if (r <= 0) return std::numeric_limits<double>::infinity();
  return std::max(0.0, double(fresh - to) / double(r));
}

int spoilStacks(std::span<ItemStack> stacks, const Rules& rules, Keeping k, double days, int* melted) {
  int rotted = 0;
  const int pieces = meltingPieces(stacks, rules);
  if (k.insulation > 0) k.iced = pieces > 0;
  for (ItemStack& s : stacks) {
    if (s.empty()) continue;
    const ItemDef& d = rules.item(s.item);
    if (d.melts()) {
      s.fresh = std::clamp(s.fresh - meltLoss(d, k, days, pieces), 0.0f, 1.0f);
      if (s.fresh > 0) continue;
      if (melted) ++*melted;
      s = {};
      continue;
    }
    if (d.shelf <= 0) continue;
    s.fresh = std::clamp(s.fresh - freshLoss(d, k, days), 0.0f, 1.0f);
    if (s.fresh > 0) continue;
    ++rotted;
    if (d.rotsTo != kNoItem) s = {d.rotsTo, s.count, 0, 1};
    else s = {};
  }
  return rotted;
}

std::string freshLabel(const ItemDef& item, float fresh, const Keeping& k, int pieces) {
  if (item.melts()) {
    const float r = meltPerDay(item, k, pieces);
    char buf[96];
    if (r <= 0) return k.tempC <= 0 ? "Frozen solid (not melting here)" : "Not melting";
    const double d = double(fresh) / double(r);
    if (d >= 2) std::snprintf(buf, sizeof buf, "Melting: gone in %.0f days here", d);
    else if (d >= 0.1) std::snprintf(buf, sizeof buf, "Melting: gone in %.1f days here", d);
    else std::snprintf(buf, sizeof buf, "Melting: nearly gone");
    return buf;
  }
  if (item.shelf <= 0) return "Keeps";
  const FreshStage st = freshStage(fresh);
  // Time to the next stage: stale, spoiled, rotten.
  const float next = st == FreshStage::Fresh ? kStaleBelow : st == FreshStage::Stale ? kSpoiledBelow : 0.0f;
  const double d = daysUntil(item, fresh, next, k);
  char buf[96];
  const char* what = st == FreshStage::Fresh ? "stale" : st == FreshStage::Stale ? "spoiled" : "rotten";
  if (!std::isfinite(d)) std::snprintf(buf, sizeof buf, "%s (not spoiling here)", freshStageName(st));
  else if (d >= 2) std::snprintf(buf, sizeof buf, "%s: %s in %.0f days here", freshStageName(st), what, d);
  else if (d >= 0.1) std::snprintf(buf, sizeof buf, "%s: %s in %.1f days here", freshStageName(st), what, d);
  else std::snprintf(buf, sizeof buf, "%s: %s soon", freshStageName(st), what);
  return buf;
}

}  // namespace pb::survival
