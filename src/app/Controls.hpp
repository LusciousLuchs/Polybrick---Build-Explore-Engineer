// Controls: every action the player can take, the keys and mouse buttons bound to it, and the text forms used in
// settings.json and the Settings window. This file has no input code, so it builds and tests anywhere; reading the
// keyboard and mouse is in ControlsInput.hpp.
//
// The controls are the same in every mode. Each action has two slots (a main and a second input) and belongs to a group:
//   General       everywhere
//   On foot       walking, in every mode
//   Building      holding a part, in every mode (survival: building mode)
//   Vehicle       driving, flying or sailing something you built
//   Orbit camera  creative's camera that circles your build (a view you switch to)
//   Editing       creative's selecting, copying, undo and files
// Building and Orbit camera sit on top of On foot: while they're on, a key they share with an On foot action is theirs
// (Tab opens the inventory, but while you hold a part it changes the attachment point). On foot actions marked staysOn
// (walking, jumping...) can't give up their keys that way: sharing one is a clash. Two actions clash when they share an
// input and can be on at the same time.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pb {

// One key, mouse button or wheel direction, with the modifier keys that must be held with it.
struct InputBind {
  enum Kind : std::uint8_t { None, Key, Mouse, WheelUp, WheelDown };
  enum Mod : std::uint8_t { Ctrl = 1, Shift = 2, Alt = 4 };
  Kind kind = None;
  int code = 0;           // key code (raylib numbering) or mouse button (0 left, 1 right, 2 middle)
  std::uint8_t mods = 0;  // Mod bits

  bool empty() const { return kind == None; }
  bool operator==(const InputBind& o) const { return kind == o.kind && code == o.code && mods == o.mods; }
  static InputBind key(int k, std::uint8_t m = 0) { return {Key, k, m}; }
  static InputBind mouse(int b, std::uint8_t m = 0) { return {Mouse, b, m}; }
  static InputBind wheel(bool up) { return {up ? WheelUp : WheelDown, 0, 0}; }
};

// Key codes used by the defaults (the same numbers as raylib's KEY_*).
namespace keys {
inline constexpr int Space = 32, Zero = 48, One = 49, A = 65, Escape = 256, Enter = 257, Tab = 258, Backspace = 259,
                     Delete = 261, Right = 262, Left = 263, Down = 264, Up = 265, PageUp = 266, PageDown = 267,
                     F1 = 290, F2 = 291, F3 = 292, F11 = 300, F12 = 301, LeftShift = 340, LeftCtrl = 341,
                     LeftAlt = 342, RightShift = 344, RightCtrl = 345, RightAlt = 346;
constexpr int letter(char c) { return A + (c - 'A'); }
}  // namespace keys

enum class ActionGroup : std::uint8_t { General, OnFoot, Building, Vehicle, Orbit, Editing };
inline constexpr int kActionGroupCount = 6;
const char* groupName(ActionGroup g);  // "On foot"
const char* groupHelp(ActionGroup g);  // one line on when the group is active

// Every action. The order is the order in the Settings window and in settings.json.
enum class Act : std::uint16_t {
  // General
  Pause, Help, HideHud, Stats, Fullscreen, Screenshot,
  // On foot
  Forward, Back, Left, Right, Jump, Sprint, Sneak, Fly, Work, UseItem, Interact, CallPets, Block, Inventory, BuildMode, TurnStation,
  NextItem, PrevItem, Slot1, Slot2, Slot3, Slot4, Slot5, Slot6, Slot7, Slot8, Slot9,
  // Building
  PlacePart, TurnPart, TurnPartBack, TipPart, TipPartSide, NextStud,
  // Vehicle
  Accelerate, Brake, SteerLeft, SteerRight, Handbrake, Boost, GearUp, GearDown, PitchDown, PitchUp, RollLeft,
  RollRight, Rise, Sink, Horn, Lights, Function1, Function2, Function3, Function4, VehicleCamera, LookBehind,
  FreeLook, GetOut, Sails, Anchor,
  // Orbit camera
  OrbitTurn, OrbitSlide, OrbitZoomIn, OrbitZoomOut, OrbitFrame,
  // Editing
  OrbitView, AddSelect, SelectBuild, Grab, PickPart, Delete, Undo, Redo, Copy, Cut, Paste, Duplicate, SelectAll,
  FileNew, FileOpen, FileSave, FileSaveAs,
  Count
};
inline constexpr int kActionCount = int(Act::Count);

struct ActionInfo {
  Act act;
  const char* id;          // "foot.jump", the key in settings.json
  ActionGroup group;
  const char* section;     // a heading inside the group ("Moving"), or ""
  const char* name;        // "Jump"
  const char* help;        // tooltip, or ""
  InputBind main, second;  // defaults
  bool held = false;       // read while held (movement), not on the press
  bool fixed = false;      // can't be changed (Esc)
  bool staysOn = false;    // On foot actions that still work under Building and the Orbit camera
};
const ActionInfo& actionInfo(Act a);
const ActionInfo* findAction(std::string_view id);

// The bindings: two slots per action.
struct Bindings {
  std::array<std::array<InputBind, 2>, kActionCount> slot;
  Bindings();  // the defaults
  const std::array<InputBind, 2>& operator[](Act a) const { return slot[std::size_t(a)]; }
  std::array<InputBind, 2>& operator[](Act a) { return slot[std::size_t(a)]; }
  bool isDefault(Act a) const;
  void reset(Act a);
  void resetGroup(ActionGroup g);
  bool operator==(const Bindings& o) const;
};

// "Ctrl+Shift+S", "Left Shift", "Mouse Left", "Wheel Up", "" for none. parseBind reads the same text back (case
// doesn't matter); false if it can't.
std::string bindText(const InputBind& b);
bool parseBind(std::string_view text, InputBind& out);
const char* keyName(int code);  // "Page Up", or nullptr for a code with no name
bool isModifierKey(int code);   // Shift, Ctrl and Alt, left or right
const std::vector<int>& bindableKeys();  // every key code that has a name

// Can these two groups be active at the same time?
bool groupsOverlap(ActionGroup a, ActionGroup b);
// Every other action that shares `b` and can be active alongside `a`.
std::vector<Act> clashes(const Bindings& bs, Act a, const InputBind& b);

// The bindings that differ from the defaults, as JSON object members ("foot.jump": ["Space", ""]); and back.
struct BindingText {
  std::string id;
  std::string main, second;
};
std::vector<BindingText> changedBindings(const Bindings& bs);
void applyBindingText(Bindings& bs, const std::vector<BindingText>& rows);  // unknown ids and bad text are skipped

// Does the action match a search? It matches on its name, its group, its section and the names of its inputs, word by
// word ("shift", "build turn").
bool actionMatches(const Bindings& bs, Act a, std::string_view query);

// "W / Up", for help text and hints; "unbound" if neither slot is set.
std::string actionKeys(const Bindings& bs, Act a);

}  // namespace pb
