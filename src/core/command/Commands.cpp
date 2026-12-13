#include "core/command/Commands.hpp"

#include <algorithm>
#include <unordered_set>

namespace pb {

namespace {

// True if any part in `group` connects to the ground or to a part outside the group.
bool connectsOutside(const Scene& s, const std::vector<PartId>& group) {
  std::unordered_set<PartId> in(group.begin(), group.end());
  for (PartId id : group)
    for (const Connection& c : s.connectionsOf(id)) {
      PartId other = c.a == id ? c.b : c.a;
      if (other == kGround || !in.count(other)) return true;
    }
  return false;
}

// Adds parts in order without requiring connections; on a collision removes what it added and reports why.
bool addAll(Scene& s, const std::vector<PartInstance>& parts, std::string& error) {
  PlacementOptions loose;
  loose.requireConnection = false;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    std::string why;
    if (!s.addPart(parts[i], loose, &why)) {
      for (std::size_t j = i; j-- > 0;) s.removePart(parts[j].id);
      error = "can't place " + s.library().part(parts[i].def).name + ": " + why;
      return false;
    }
  }
  return true;
}

ApplyResult applyPlace(Scene& s, const PlaceParts& c) {
  ApplyResult r;
  if (c.parts.empty()) {
    r.error = "nothing to place";
    return r;
  }
  PlaceParts done = c;
  for (PartInstance& p : done.parts)
    if (p.id == kGround) p.id = s.allocateId();
  if (!addAll(s, done.parts, r.error)) return r;
  std::vector<PartId> ids;
  for (const PartInstance& p : done.parts) ids.push_back(p.id);
  if (c.requireConnection && !connectsOutside(s, ids)) {
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) s.removePart(*it);
    r.error = "not connected to anything";
    return r;
  }
  r.ok = true;
  r.applied = std::move(done);
  r.inverse = RemoveParts{ids};
  return r;
}

ApplyResult applyRemove(Scene& s, const RemoveParts& c) {
  ApplyResult r;
  for (PartId id : c.ids)
    if (!s.find(id) || std::count(c.ids.begin(), c.ids.end(), id) != 1) {
      r.error = "part " + std::to_string(id) + " doesn't exist or is listed twice";
      return r;
    }
  PlaceParts back;
  back.requireConnection = false;  // putting parts back exactly as they were
  for (PartId id : c.ids) {
    PartInstance p;
    s.removePart(id, &p);
    back.parts.push_back(p);
  }
  r.ok = true;
  r.inverse = std::move(back);
  return r;
}

ApplyResult applyPaint(Scene& s, const PaintParts& c) {
  ApplyResult r;
  if (c.ids.size() != c.colors.size()) {
    r.error = "one colour per part";
    return r;
  }
  PaintParts back;
  for (std::size_t i = 0; i < c.ids.size(); ++i) {
    const PartInstance* p = s.find(c.ids[i]);
    if (!p || c.colors[i] >= s.library().colorCount()) {
      r.error = "unknown part or colour";
      return r;
    }
    back.ids.push_back(p->id);
    back.colors.push_back(p->color);
  }
  for (std::size_t i = 0; i < c.ids.size(); ++i) s.setColor(c.ids[i], c.colors[i]);
  r.ok = true;
  r.inverse = std::move(back);
  return r;
}

ApplyResult applyMove(Scene& s, const MoveParts& c) {
  ApplyResult r;
  std::vector<PartInstance> old;
  std::vector<PartId> ids;
  for (const PartInstance& p : c.to) {
    const PartInstance* cur = s.find(p.id);
    if (!cur || cur->def != p.def) {
      r.error = "part " + std::to_string(p.id) + " doesn't exist";
      return r;
    }
    old.push_back(*cur);
    ids.push_back(p.id);
  }
  for (PartId id : ids) s.removePart(id);
  std::string why;
  if (!addAll(s, c.to, why)) {
    addAll(s, old, why);  // put them back where they were
    r.error = why;
    return r;
  }
  if (c.requireConnection && !connectsOutside(s, ids)) {
    for (PartId id : ids) s.removePart(id);
    addAll(s, old, why);
    r.error = "not connected to anything";
    return r;
  }
  r.ok = true;
  r.inverse = MoveParts{old, false};
  return r;
}

}  // namespace

ApplyResult execute(Scene& scene, const Command& cmd) {
  const std::size_t mark = scene.eventMark();
  ApplyResult r = std::visit(
      [&](const auto& c) -> ApplyResult {
        using T = std::decay_t<decltype(c)>;
        if constexpr (std::is_same_v<T, PlaceParts>) return applyPlace(scene, c);
        else if constexpr (std::is_same_v<T, RemoveParts>) return applyRemove(scene, c);
        else if constexpr (std::is_same_v<T, PaintParts>) return applyPaint(scene, c);
        else return applyMove(scene, c);
      },
      cmd);
  if (!r.ok) scene.dropEventsSince(mark);
  else if (!std::holds_alternative<PlaceParts>(cmd)) r.applied = cmd;
  return r;
}

bool runTransaction(Scene& scene, std::vector<Command>& cmds, std::vector<Command>& inverses, std::string* error) {
  std::vector<Command> applied;
  inverses.clear();
  for (const Command& c : cmds) {
    ApplyResult r = execute(scene, c);
    if (!r.ok) {
      for (auto it = inverses.rbegin(); it != inverses.rend(); ++it) execute(scene, *it);
      inverses.clear();
      if (error) *error = r.error;
      return false;
    }
    applied.push_back(std::move(r.applied));
    inverses.push_back(std::move(r.inverse));
  }
  cmds = std::move(applied);
  return !cmds.empty();
}

bool History::run(Executor& ex, std::vector<Command> cmds, std::string* error) {
  Transaction t;
  if (cmds.empty() || !ex.submit(cmds, t.inverse, error)) return false;
  t.forward = std::move(cmds);
  done_.push_back(std::move(t));
  undone_.clear();
  return true;
}

bool History::undo(Executor& ex, std::string* error) {
  if (done_.empty()) return false;
  Transaction t = std::move(done_.back());
  done_.pop_back();
  std::vector<Command> back(t.inverse.rbegin(), t.inverse.rend()), unused;
  if (!ex.submit(back, unused, error)) return false;  // someone else changed those parts; the step is dropped
  undone_.push_back(std::move(t));
  return true;
}

bool History::redo(Executor& ex, std::string* error) {
  if (undone_.empty()) return false;
  Transaction t = std::move(undone_.back());
  undone_.pop_back();
  std::vector<Command> again = t.forward;
  if (!ex.submit(again, t.inverse, error)) return false;
  t.forward = std::move(again);
  done_.push_back(std::move(t));
  return true;
}

}  // namespace pb
