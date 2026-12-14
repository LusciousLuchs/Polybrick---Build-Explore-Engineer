#include "app/ControlsInput.hpp"

#include <algorithm>
#include <cmath>

#include "compat/raylib.hpp"

using namespace foundry::compat;

namespace pb {

namespace {

unsigned bit(ActionGroup g) { return 1u << unsigned(g); }

// Every group that can be on alongside g.
unsigned overlapping(ActionGroup g) {
  unsigned m = 0;
  for (int i = 0; i < kActionGroupCount; ++i)
    if (groupsOverlap(g, ActionGroup(i))) m |= bit(ActionGroup(i));
  return m;
}

std::uint8_t heldMods() {
  std::uint8_t m = 0;
  if (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) m |= InputBind::Ctrl;
  if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) m |= InputBind::Shift;
  if (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT)) m |= InputBind::Alt;
  return m;
}

std::uint8_t modOfKey(int code) {
  switch (code) {
    case KEY_LEFT_CONTROL: case KEY_RIGHT_CONTROL: return InputBind::Ctrl;
    case KEY_LEFT_SHIFT: case KEY_RIGHT_SHIFT: return InputBind::Shift;
    case KEY_LEFT_ALT: case KEY_RIGHT_ALT: return InputBind::Alt;
    default: return 0;
  }
}

// Modifiers that actions in these groups use as plain keys: holding them doesn't block a press.
std::uint8_t plainMods(const Bindings& bs, unsigned groups) {
  std::uint8_t m = 0;
  for (int i = 0; i < kActionCount; ++i) {
    const ActionInfo& o = actionInfo(Act(i));
    if (!(groups & bit(o.group))) continue;
    for (const InputBind& b : bs[o.act])
      if (b.kind == InputBind::Key && b.mods == 0) m |= modOfKey(b.code);
  }
  return m;
}

bool sameInput(const InputBind& a, const InputBind& b) { return a.kind == b.kind && a.code == b.code; }

bool inputDown(const InputBind& b) {
  switch (b.kind) {
    case InputBind::Key: return IsKeyDown(b.code);
    case InputBind::Mouse: return IsMouseButtonDown(b.code);
    case InputBind::WheelUp: return GetMouseWheelMove() > 0;
    case InputBind::WheelDown: return GetMouseWheelMove() < 0;
    default: return false;
  }
}

bool inputPressed(const InputBind& b) {
  switch (b.kind) {
    case InputBind::Key: return IsKeyPressed(b.code);
    case InputBind::Mouse: return IsMouseButtonPressed(b.code);
    case InputBind::WheelUp: return GetMouseWheelMove() > 0;
    case InputBind::WheelDown: return GetMouseWheelMove() < 0;
    default: return false;
  }
}

// Another binding of the same input in these groups, with more modifiers, all held: it wins.
bool beaten(const Bindings& bs, Act self, const InputBind& b, unsigned groups, std::uint8_t held) {
  for (int i = 0; i < kActionCount; ++i) {
    const ActionInfo& o = actionInfo(Act(i));
    if (o.act == self || !(groups & bit(o.group))) continue;
    for (const InputBind& c : bs[o.act])
      if (sameInput(c, b) && c.mods != b.mods && (c.mods & b.mods) == b.mods && (held & c.mods) == c.mods) return true;
  }
  return false;
}

bool slotPressed(const Bindings& bs, Act a, const InputBind& b, unsigned groups) {
  if (b.empty() || !inputPressed(b)) return false;
  const std::uint8_t held = heldMods(), ign = plainMods(bs, groups);
  if ((held & b.mods) != b.mods || ((held & ~b.mods) & ~ign) != 0) return false;
  return !beaten(bs, a, b, groups, held);
}

bool slotDown(const Bindings& bs, Act a, const InputBind& b, unsigned groups) {
  if (b.empty() || !inputDown(b)) return false;
  const std::uint8_t held = heldMods();
  if ((held & b.mods) != b.mods) return false;
  return !beaten(bs, a, b, groups, held);
}

double captureTime_ = -1;
bool capturing_ = false;

}  // namespace

bool actDown(const Bindings& bs, Act a) {
  const unsigned g = overlapping(actionInfo(a).group);
  for (const InputBind& b : bs[a])
    if (slotDown(bs, a, b, g)) return true;
  return false;
}

bool actPressed(const Bindings& bs, Act a) {
  const unsigned g = overlapping(actionInfo(a).group);
  for (const InputBind& b : bs[a])
    if (slotPressed(bs, a, b, g)) return true;
  return false;
}

float actWheel(const Bindings& bs, Act a) {
  const float w = GetMouseWheelMove();
  float out = 0;
  for (const InputBind& b : bs[a]) {
    if (b.kind == InputBind::WheelUp && w > 0) out = std::max(out, w);
    if (b.kind == InputBind::WheelDown && w < 0) out = std::max(out, -w);
  }
  return out;
}

// ---- PlayerControls -------------------------------------------------------------------------------------------------

void PlayerControls::setGroups(std::initializer_list<ActionGroup> on) {
  groups_ = bit(ActionGroup::General);
  for (ActionGroup g : on) groups_ |= bit(g);
}

bool PlayerControls::usable(Act a, const InputBind& b) const {
  const ActionInfo& ai = actionInfo(a);
  if (!(groups_ & bit(ai.group))) return false;
  if (ai.group != ActionGroup::OnFoot) return true;
  // An overlay that's on takes the On foot inputs it shares.
  for (int i = 0; i < kActionCount; ++i) {
    const ActionInfo& o = actionInfo(Act(i));
    if ((o.group != ActionGroup::Building && o.group != ActionGroup::Orbit) || !(groups_ & bit(o.group))) continue;
    for (const InputBind& c : s_.controls[o.act])
      if (c == b) return false;
  }
  return true;
}

bool PlayerControls::pressed(Act a) const {
  for (const InputBind& b : s_.controls[a])
    if (usable(a, b) && slotPressed(s_.controls, a, b, groups_)) return true;
  return false;
}

bool PlayerControls::down(Act a) const {
  for (const InputBind& b : s_.controls[a])
    if (usable(a, b) && slotDown(s_.controls, a, b, groups_)) return true;
  return false;
}

float PlayerControls::wheel(Act a) const {
  if (!(groups_ & bit(actionInfo(a).group))) return 0;
  const float w = GetMouseWheelMove();
  float out = 0;
  for (const InputBind& b : s_.controls[a]) {
    if (!usable(a, b)) continue;
    if (b.kind == InputBind::WheelUp && w > 0) out = std::max(out, w);
    if (b.kind == InputBind::WheelDown && w < 0) out = std::max(out, -w);
  }
  return out;
}

WalkInput PlayerControls::walk() {
  WalkInput in;
  if (down(Act::Forward)) in.forward += 1;
  if (down(Act::Back)) in.forward -= 1;
  if (down(Act::Left)) in.side += 1;
  if (down(Act::Right)) in.side -= 1;
  in.jump = down(Act::Jump);
  if (s_.sprintToggle) {
    if (pressed(Act::Sprint)) sprintOn_ = !sprintOn_;
    if (in.forward <= 0 && in.side == 0) sprintOn_ = false;  // stopping ends a toggled sprint
    in.sprint = sprintOn_;
  } else {
    in.sprint = down(Act::Sprint);
  }
  if (s_.sneakToggle) {
    if (pressed(Act::Sneak)) sneakOn_ = !sneakOn_;
    in.sneak = sneakOn_;
  } else {
    in.sneak = down(Act::Sneak);
  }
  return in;
}

// ---- Recording ------------------------------------------------------------------------------------------------------

void BindRecorder::start(Act a, int slot) {
  active_ = true;
  armed_ = false;
  act_ = a;
  slot_ = slot;
  pendingMod_ = 0;
}

bool BindRecorder::poll(InputBind& out, bool& cancelled) {
  cancelled = false;
  if (!active_) return false;
  // Wait for the click that started recording to be let go, so it isn't caught.
  if (!armed_) {
    if (!IsMouseButtonDown(0) && !IsMouseButtonDown(1) && !IsMouseButtonDown(2)) armed_ = true;
    return false;
  }
  if (IsKeyPressed(KEY_ESCAPE)) {
    active_ = false;
    cancelled = true;
    return false;
  }
  const std::uint8_t mods = heldMods();
  auto done = [&](InputBind b) {
    out = b;
    active_ = false;
    return true;
  };
  for (int k : bindableKeys()) {
    if (k == KEY_ESCAPE || !IsKeyPressed(k)) continue;
    if (isModifierKey(k)) {
      pendingMod_ = k;  // a modifier alone binds when it's let go with nothing else pressed
      continue;
    }
    return done(InputBind::key(k, mods));
  }
  for (int b = 0; b < 3; ++b)
    if (IsMouseButtonPressed(b)) return done(InputBind::mouse(b, mods));
  const float w = GetMouseWheelMove();
  if (w != 0) return done(InputBind::wheel(w > 0));
  if (pendingMod_ != 0 && IsKeyReleased(pendingMod_)) return done(InputBind::key(pendingMod_));
  return false;
}

void noteBindingCapture(bool active) {
  if (active) capturing_ = true;
  else if (capturing_) {
    capturing_ = false;
    captureTime_ = GetTime();
  }
}

bool bindingInProgress() { return capturing_ || (captureTime_ >= 0 && GetTime() - captureTime_ < 0.15); }

}  // namespace pb
