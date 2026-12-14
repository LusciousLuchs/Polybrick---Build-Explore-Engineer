// Reading the keyboard and mouse through the player's bindings (Settings > Controls).
//
// Modifier keys: an input bound with Ctrl, Shift or Alt needs them held. Other modifiers held at the same time stop a
// press matching, except the ones active actions use as plain keys (Shift sprints and Ctrl sneaks, so E still opens a
// workstation while you sneak). When two active bindings of the same key both match, the one with more modifiers wins:
// Shift+R turns a part back without also turning it forward, and in creative Ctrl+A selects all without also stepping
// left.
#pragma once

#include "app/Controls.hpp"
#include "app/Settings.hpp"
#include "game/Walker.hpp"

namespace pb {

// Without a mode's context (menus, the window as a whole): every group that can be on alongside the action's.
bool actDown(const Bindings& b, Act a);     // held now
bool actPressed(const Bindings& b, Act a);  // pressed this frame
float actWheel(const Bindings& b, Act a);   // wheel notches this frame on a wheel binding of the action (>= 0)

// The player's controls in a mode, read the same way in every mode. The mode says which groups are on. Building and
// the Orbit camera are overlays: while one is on, an On foot action doesn't answer to an input the overlay also uses
// (Tab opens the inventory, but while you hold a part it changes the attachment point).
class PlayerControls {
 public:
  explicit PlayerControls(const Settings& s) : s_(s) {}
  void setGroups(std::initializer_list<ActionGroup> on);  // General is always on
  void enable(ActionGroup g, bool on) { groups_ = on ? groups_ | (1u << unsigned(g)) : groups_ & ~(1u << unsigned(g)); }
  bool pressed(Act a) const;
  bool down(Act a) const;
  float wheel(Act a) const;
  // Walking: the movement keys, with Settings' hold/toggle choice for Sprint and Sneak.
  WalkInput walk();
  void resetToggles() { sprintOn_ = sneakOn_ = false; }

 private:
  bool usable(Act a, const InputBind& b) const;  // not taken by an overlay or a more specific binding
  const Settings& s_;
  unsigned groups_ = 0;
  bool sprintOn_ = false, sneakOn_ = false;
};

// Recording a new binding in the Settings window.
class BindRecorder {
 public:
  void start(Act a, int slot);
  void cancel() { active_ = false; }
  bool active() const { return active_; }
  Act action() const { return act_; }
  int slot() const { return slot_; }
  // Call once a frame while active. True when an input was caught (in `out`); `cancelled` when Esc was pressed.
  bool poll(InputBind& out, bool& cancelled);

 private:
  bool active_ = false, armed_ = false;
  Act act_ = Act::Pause;
  int slot_ = 0;
  int pendingMod_ = 0;
};

// True while the Settings window is waiting for a key, and just after it caught one: games ignore input then.
bool bindingInProgress();
void noteBindingCapture(bool active);

}  // namespace pb
