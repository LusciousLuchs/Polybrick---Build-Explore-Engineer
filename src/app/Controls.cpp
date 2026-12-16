#include "app/Controls.hpp"

#include <algorithm>
#include <cctype>

namespace pb {

namespace {

using K = InputBind;
namespace k = keys;
constexpr std::uint8_t kCtrl = InputBind::Ctrl, kShift = InputBind::Shift;
K key(int c, std::uint8_t m = 0) { return K::key(c, m); }
K L(char c, std::uint8_t m = 0) { return K::key(k::letter(c), m); }
const K none{};
const K mouseL = K::mouse(0), mouseR = K::mouse(1), mouseM = K::mouse(2);

// The table. Keep it in Act order (checked at start-up by actionInfo).
std::vector<ActionInfo> makeTable() {
  using G = ActionGroup;
  std::vector<ActionInfo> t;
  t.reserve(kActionCount);  // add() hands back references into it
  auto add = [&](Act a, const char* id, G g, const char* sec, const char* name, const char* help, K m, K s = {}) -> ActionInfo& {
    t.push_back({a, id, g, sec, name, help, m, s});
    return t.back();
  };
  // General
  add(Act::Pause, "general.pause", G::General, "", "Pause / back", "Closes the open window, or pauses the game. Always Esc.",
      key(k::Escape)).fixed = true;
  add(Act::Help, "general.help", G::General, "", "Show the controls", "", key(k::F1));
  add(Act::HideHud, "general.hide_hud", G::General, "", "Hide the interface", "For clean screenshots. Press again to bring it back.",
      key(k::F2));
  add(Act::Stats, "general.stats", G::General, "", "Performance figures", "Frame rate, and where each frame's time goes.", key(k::F3));
  add(Act::Fullscreen, "general.fullscreen", G::General, "", "Full screen on/off", "", key(k::F11));
  add(Act::Screenshot, "general.screenshot", G::General, "", "Screenshot", "Saved to Documents\\PolyBrick\\Screenshots.", key(k::F12));

  // On foot
  for (auto [a, id, name, m, s] : {std::tuple{Act::Forward, "foot.forward", "Walk forward", L('W'), key(k::Up)},
                                   {Act::Back, "foot.back", "Walk back", L('S'), key(k::Down)},
                                   {Act::Left, "foot.left", "Step left", L('A'), key(k::Left)},
                                   {Act::Right, "foot.right", "Step right", L('D'), key(k::Right)}}) {
    ActionInfo& i = add(a, id, G::OnFoot, "Moving", name, "", m, s);
    i.held = i.staysOn = true;
  }
  {
    ActionInfo& j = add(Act::Jump, "foot.jump", G::OnFoot, "Moving", "Jump", "Hold in water to swim up; flying, to rise.", key(k::Space));
    j.held = j.staysOn = true;
    ActionInfo& r = add(Act::Sprint, "foot.sprint", G::OnFoot, "Moving", "Sprint", "Uses stamina. Hold or toggle: see Sprint mode above.",
                        key(k::LeftShift));
    r.held = r.staysOn = true;
    ActionInfo& n = add(Act::Sneak, "foot.sneak", G::OnFoot, "Moving", "Sneak",
                        "Slower and quieter: animals hear you from half as far. Digging, a tool takes a single stud. Flying, it takes you down.", key(k::LeftCtrl), L('C'));
    n.held = n.staysOn = true;
    add(Act::Fly, "foot.fly", G::OnFoot, "Moving", "Fly on/off", "Creative only. Jump rises, Sneak sinks, Sprint goes fast.", L('F'))
        .staysOn = true;
  }
  {
    ActionInfo& w = add(Act::Work, "foot.work", G::OnFoot, "Doing", "Work / strike / select",
                        "Survival: hold to chop, dig, mine, butcher or take apart what you aim at; strikes an animal.\n"
                        "Creative: selects the part you aim at.", mouseL);
    w.held = w.staysOn = true;
  }
  add(Act::UseItem, "foot.use", G::OnFoot, "Doing", "Use what's in your hand",
      "Eat, drink, fill a pot, or place a workstation or a block of ground. Aimed at an animal that eats what you hold: feed "
      "it (to tame it, or to heal your own).", mouseR);
  add(Act::Interact, "foot.interact", G::OnFoot, "Doing", "Open / drink / your animal",
      "Opens the workstation you aim at; drinks from water; aimed at one of your animals, opens its card (name, follow or "
      "stay, set free).", L('E'))
      .staysOn = true;
  add(Act::CallPets, "foot.call_pets", G::OnFoot, "Doing", "Call your animals",
      "Survival: every animal you've tamed within 80 m stops staying put and comes to you.", L('X'));
  add(Act::Block, "foot.block", G::OnFoot, "Doing", "Raise your shield",
      "Survival: hold to raise the shield you wear. It stops a share of blows from in front, for stamina, and shoves the "
      "attacker back; you move slowly and can't strike behind it.", L('Z'))
      .held = true;
  add(Act::Inventory, "foot.inventory", G::OnFoot, "Doing", "Inventory / part browser",
      "Survival: your things, and making them. Creative: frees the mouse for the part browser and colours.", L('I'), key(k::Tab));
  add(Act::BuildMode, "foot.build", G::OnFoot, "Doing", "Building mode on/off",
      "Survival: build with the parts you've made. Creative is always building.", L('B'))
      .staysOn = true;
  add(Act::TurnStation, "foot.turn_station", G::OnFoot, "Doing", "Turn a workstation", "Before you place it.", L('R'));
  add(Act::NextItem, "foot.next_item", G::OnFoot, "Hotbar", "Next item", "", K::wheel(false));
  add(Act::PrevItem, "foot.prev_item", G::OnFoot, "Hotbar", "Previous item", "", K::wheel(true));
  {
    static const char* ids[] = {"foot.slot1", "foot.slot2", "foot.slot3", "foot.slot4", "foot.slot5",
                                "foot.slot6", "foot.slot7", "foot.slot8", "foot.slot9"};
    static const char* names[] = {"Hotbar slot 1", "Hotbar slot 2", "Hotbar slot 3", "Hotbar slot 4", "Hotbar slot 5",
                                  "Hotbar slot 6", "Hotbar slot 7", "Hotbar slot 8", "Hotbar slot 9"};
    for (int i = 0; i < 9; ++i)
      add(Act(int(Act::Slot1) + i), ids[i], G::OnFoot, "Hotbar", names[i], "", key(k::One + i)).staysOn = true;
  }

  // Building
  add(Act::PlacePart, "build.place", G::Building, "", "Place the part", "", mouseR);
  add(Act::TurnPart, "build.turn", G::Building, "", "Turn the part", "A quarter turn.", L('R'));
  add(Act::TurnPartBack, "build.turn_back", G::Building, "", "Turn the part the other way", "", L('R', kShift));
  add(Act::TipPart, "build.tip", G::Building, "", "Tip the part forward", "", L('T'));
  add(Act::TipPartSide, "build.tip_side", G::Building, "", "Tip the part sideways", "", L('T', kShift));
  add(Act::NextStud, "build.next_stud", G::Building, "", "Next attachment point",
      "Changes which stud of the part goes where you aim.", key(k::Tab));

  // Vehicle
  auto veh = [&](Act a, const char* id, const char* sec, const char* name, const char* help, K m, bool held) {
    add(a, id, G::Vehicle, sec, name, help, m).held = held;
  };
  veh(Act::Accelerate, "vehicle.accelerate", "Driving", "Accelerate", "Throttle for wheels, propellers and rotors.", L('W'), true);
  veh(Act::Brake, "vehicle.brake", "Driving", "Brake / reverse", "", L('S'), true);
  veh(Act::SteerLeft, "vehicle.steer_left", "Driving", "Steer left", "Steering wheels, rudders and tail rotors.", L('A'), true);
  veh(Act::SteerRight, "vehicle.steer_right", "Driving", "Steer right", "", L('D'), true);
  veh(Act::Handbrake, "vehicle.handbrake", "Driving", "Handbrake", "", key(k::Space), true);
  veh(Act::Boost, "vehicle.boost", "Driving", "Boost", "Full power while held.", key(k::LeftShift), true);
  veh(Act::GearUp, "vehicle.gear_up", "Driving", "Gear up", "For gearboxes set to manual.", L('R'), false);
  veh(Act::GearDown, "vehicle.gear_down", "Driving", "Gear down", "", L('F'), false);
  veh(Act::PitchDown, "vehicle.pitch_down", "Flying and diving", "Nose down", "Aircraft and submarines.", key(k::Up), true);
  veh(Act::PitchUp, "vehicle.pitch_up", "Flying and diving", "Nose up", "", key(k::Down), true);
  veh(Act::RollLeft, "vehicle.roll_left", "Flying and diving", "Roll left", "", key(k::Left), true);
  veh(Act::RollRight, "vehicle.roll_right", "Flying and diving", "Roll right", "", key(k::Right), true);
  veh(Act::Rise, "vehicle.rise", "Flying and diving", "Rise", "Helicopter lift; submarines surface.", L('Q'), true);
  veh(Act::Sink, "vehicle.sink", "Flying and diving", "Sink", "Less lift; submarines dive.", L('Z'), true);
  veh(Act::Horn, "vehicle.horn", "Machine", "Horn", "", L('H'), true);
  veh(Act::Lights, "vehicle.lights", "Machine", "Lights on/off", "", L('L'), false);
  veh(Act::Function1, "vehicle.function1", "Machine", "Function 1",
      "Each vehicle chooses what its functions drive: a crane arm, a tipper, doors, a winch.", key(k::One), true);
  veh(Act::Function2, "vehicle.function2", "Machine", "Function 2", "", key(k::One + 1), true);
  veh(Act::Function3, "vehicle.function3", "Machine", "Function 3", "", key(k::One + 2), true);
  veh(Act::Function4, "vehicle.function4", "Machine", "Function 4", "", key(k::One + 3), true);
  veh(Act::VehicleCamera, "vehicle.camera", "Camera", "Change camera", "Behind, driver's seat, or far.", L('V'), false);
  veh(Act::LookBehind, "vehicle.look_behind", "Camera", "Look behind", "", L('C'), true);
  veh(Act::FreeLook, "vehicle.free_look", "Camera", "Look around", "Hold to look with the mouse without steering.",
      key(k::LeftAlt), true);
  veh(Act::GetOut, "vehicle.get_out", "Camera", "Get out", "", L('E'), false);
  veh(Act::Sails, "vehicle.sails", "Sailing", "Set / furl the sails", "At a boat's helm: sails up to catch the wind, or furled.",
      L('T'), false);
  veh(Act::Anchor, "vehicle.anchor", "Sailing", "Drop / raise the anchor", "At a boat's helm, if it has an anchor.", L('X'), false);

  // Orbit camera
  auto orb = [&](Act a, const char* id, const char* name, const char* help, K m, K s, bool held) {
    add(a, id, G::Orbit, "", name, help, m, s).held = held;
  };
  orb(Act::OrbitTurn, "orbit.turn", "Turn the view (hold and move the mouse)", "", mouseM, none, true);
  orb(Act::OrbitSlide, "orbit.slide", "Slide the view (hold and move the mouse)", "The walking keys slide it too.",
      K::mouse(2, kShift), none, true);
  orb(Act::OrbitZoomIn, "orbit.zoom_in", "Zoom in", "", K::wheel(true), key(k::PageUp), true);
  orb(Act::OrbitZoomOut, "orbit.zoom_out", "Zoom out", "", K::wheel(false), key(k::PageDown), true);
  orb(Act::OrbitFrame, "orbit.frame", "Frame the selection", "", key(330), key(268), false);

  // Editing (creative)
  auto ed = [&](Act a, const char* id, const char* sec, const char* name, const char* help, K m, K s = {}) {
    add(a, id, G::Editing, sec, name, help, m, s);
  };
  ed(Act::OrbitView, "edit.orbit_view", "Parts", "Orbit camera on/off", "Switch between walking and a camera that circles your build.",
     L('O'));
  ed(Act::AddSelect, "edit.add_select", "Parts", "Add to the selection", "", K::mouse(0, kShift));
  ed(Act::SelectBuild, "edit.select_build", "Parts", "Select the whole build", "Every part joined to the one you click.",
     K::mouse(0, InputBind::Alt));
  ed(Act::Grab, "edit.grab", "Parts", "Pick up the selection", "Move it somewhere else.", L('G'));
  ed(Act::PickPart, "edit.pick", "Parts", "Copy part and colour", "Hold the part you aim at, in its colour.", L('Q'));
  ed(Act::Delete, "edit.delete", "Parts", "Delete the selection", "", key(k::Delete), key(k::Backspace));
  ed(Act::Undo, "edit.undo", "Edit", "Undo", "", L('Z', kCtrl));
  ed(Act::Redo, "edit.redo", "Edit", "Redo", "", L('Y', kCtrl), L('Z', kCtrl | kShift));
  ed(Act::Copy, "edit.copy", "Edit", "Copy", "", L('C', kCtrl));
  ed(Act::Cut, "edit.cut", "Edit", "Cut", "", L('X', kCtrl));
  ed(Act::Paste, "edit.paste", "Edit", "Paste", "", L('V', kCtrl));
  ed(Act::Duplicate, "edit.duplicate", "Edit", "Duplicate", "", L('D', kCtrl));
  ed(Act::SelectAll, "edit.select_all", "Edit", "Select all", "", L('A', kCtrl));
  ed(Act::FileNew, "edit.new", "File", "New", "", L('N', kCtrl));
  ed(Act::FileOpen, "edit.open", "File", "Open", "", L('O', kCtrl));
  ed(Act::FileSave, "edit.save", "File", "Save", "", L('S', kCtrl));
  ed(Act::FileSaveAs, "edit.save_as", "File", "Save as", "", L('S', kCtrl | kShift));
  return t;
}

const std::vector<ActionInfo>& table() {
  static const std::vector<ActionInfo> t = makeTable();
  return t;
}

struct KeyName {
  int code;
  const char* name;
};
const std::vector<KeyName>& keyNames() {
  static const std::vector<KeyName> v = [] {
    std::vector<KeyName> n;
    static const char* letters[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"};
    for (int i = 0; i < 26; ++i) n.push_back({k::A + i, letters[i]});
    static const char* digits[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
    for (int i = 0; i < 10; ++i) n.push_back({k::Zero + i, digits[i]});
    static const char* fkeys[] = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"};
    for (int i = 0; i < 12; ++i) n.push_back({k::F1 + i, fkeys[i]});
    static const char* pad[] = {"Num 0", "Num 1", "Num 2", "Num 3", "Num 4", "Num 5", "Num 6", "Num 7", "Num 8", "Num 9"};
    for (int i = 0; i < 10; ++i) n.push_back({320 + i, pad[i]});
    for (KeyName kn : std::initializer_list<KeyName>{
             {32, "Space"}, {39, "Apostrophe"}, {44, "Comma"}, {45, "Minus"}, {46, "Period"}, {47, "Slash"},
             {59, "Semicolon"}, {61, "Equals"}, {91, "Left Bracket"}, {92, "Backslash"}, {93, "Right Bracket"},
             {96, "Backquote"}, {256, "Esc"}, {257, "Enter"}, {258, "Tab"}, {259, "Backspace"}, {260, "Insert"},
             {261, "Delete"}, {262, "Right"}, {263, "Left"}, {264, "Down"}, {265, "Up"}, {266, "Page Up"},
             {267, "Page Down"}, {268, "Home"}, {269, "End"}, {280, "Caps Lock"}, {281, "Scroll Lock"},
             {282, "Num Lock"}, {283, "Print Screen"}, {284, "Pause Key"}, {330, "Num Decimal"}, {331, "Num Divide"},
             {332, "Num Multiply"}, {333, "Num Minus"}, {334, "Num Plus"}, {335, "Num Enter"}, {336, "Num Equals"},
             {340, "Left Shift"}, {341, "Left Ctrl"}, {342, "Left Alt"}, {344, "Right Shift"}, {345, "Right Ctrl"},
             {346, "Right Alt"}})
      n.push_back(kn);
    return n;
  }();
  return v;
}

std::string lower(std::string_view s) {
  std::string o(s);
  for (char& c : o) c = char(std::tolower(static_cast<unsigned char>(c)));
  return o;
}
std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}
std::vector<std::string> words(std::string_view s) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (std::isalnum(static_cast<unsigned char>(c))) cur += char(std::tolower(static_cast<unsigned char>(c)));
    else if (!cur.empty()) out.push_back(std::move(cur)), cur.clear();
  }
  if (!cur.empty()) out.push_back(std::move(cur));
  return out;
}

}  // namespace

const char* groupName(ActionGroup g) {
  switch (g) {
    case ActionGroup::General: return "General";
    case ActionGroup::OnFoot: return "On foot";
    case ActionGroup::Building: return "Building";
    case ActionGroup::Vehicle: return "Vehicle";
    case ActionGroup::Orbit: return "Orbit camera";
    case ActionGroup::Editing: return "Editing";
  }
  return "";
}

const char* groupHelp(ActionGroup g) {
  switch (g) {
    case ActionGroup::General: return "Everywhere in the game.";
    case ActionGroup::OnFoot: return "Walking, in every mode.";
    case ActionGroup::Building: return "Holding a part, in every mode (survival: building mode). Walking keys still work.";
    case ActionGroup::Vehicle: return "Driving, flying or sailing something you built. Vehicles arrive in a later update; set your keys now.";
    case ActionGroup::Orbit: return "Creative: the camera that circles your build. Walking keys slide it.";
    case ActionGroup::Editing: return "Creative: selecting, copying, undo and files.";
  }
  return "";
}

const ActionInfo& actionInfo(Act a) { return table()[std::size_t(a)]; }

const ActionInfo* findAction(std::string_view id) {
  for (const ActionInfo& i : table())
    if (id == i.id) return &i;
  return nullptr;
}

Bindings::Bindings() {
  for (const ActionInfo& i : table()) slot[std::size_t(i.act)] = {i.main, i.second};
}
bool Bindings::isDefault(Act a) const {
  const ActionInfo& i = actionInfo(a);
  return (*this)[a][0] == i.main && (*this)[a][1] == i.second;
}
void Bindings::reset(Act a) {
  const ActionInfo& i = actionInfo(a);
  (*this)[a] = {i.main, i.second};
}
void Bindings::resetGroup(ActionGroup g) {
  for (const ActionInfo& i : table())
    if (i.group == g) reset(i.act);
}
bool Bindings::operator==(const Bindings& o) const { return slot == o.slot; }

const char* keyName(int code) {
  for (const KeyName& n : keyNames())
    if (n.code == code) return n.name;
  return nullptr;
}

const std::vector<int>& bindableKeys() {
  static const std::vector<int> v = [] {
    std::vector<int> o;
    for (const KeyName& n : keyNames()) o.push_back(n.code);
    return o;
  }();
  return v;
}

bool isModifierKey(int code) { return code >= k::LeftShift && code <= k::RightAlt && code != 343; }

std::string bindText(const InputBind& b) {
  if (b.kind == InputBind::None) return "";
  std::string s;
  if (b.mods & InputBind::Ctrl) s += "Ctrl+";
  if (b.mods & InputBind::Shift) s += "Shift+";
  if (b.mods & InputBind::Alt) s += "Alt+";
  switch (b.kind) {
    case InputBind::Key: {
      const char* n = keyName(b.code);
      s += n ? n : "Key " + std::to_string(b.code);
      break;
    }
    case InputBind::Mouse: s += b.code == 0 ? "Mouse Left" : b.code == 1 ? "Mouse Right" : b.code == 2 ? "Mouse Middle" : "Mouse " + std::to_string(b.code + 1); break;
    case InputBind::WheelUp: s += "Wheel Up"; break;
    case InputBind::WheelDown: s += "Wheel Down"; break;
    default: break;
  }
  return s;
}

bool parseBind(std::string_view text, InputBind& out) {
  out = {};
  text = trim(text);
  if (text.empty()) return true;  // unbound
  std::uint8_t mods = 0;
  // Modifiers come first, each followed by '+'. A key name never contains '+'.
  while (true) {
    const std::size_t plus = text.find('+');
    if (plus == std::string_view::npos) break;
    const std::string m = lower(trim(text.substr(0, plus)));
    if (m == "ctrl" || m == "control") mods |= InputBind::Ctrl;
    else if (m == "shift") mods |= InputBind::Shift;
    else if (m == "alt") mods |= InputBind::Alt;
    else return false;
    text = trim(text.substr(plus + 1));
  }
  const std::string n = lower(text);
  if (n == "mouse left") out = InputBind::mouse(0, mods);
  else if (n == "mouse right") out = InputBind::mouse(1, mods);
  else if (n == "mouse middle") out = InputBind::mouse(2, mods);
  else if (n == "wheel up") out = InputBind::wheel(true);
  else if (n == "wheel down") out = InputBind::wheel(false);
  else if (n.rfind("key ", 0) == 0) {
    int c = 0;
    for (char ch : n.substr(4)) {
      if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
      c = c * 10 + (ch - '0');
      if (c > 1000) return false;
    }
    out = InputBind::key(c, mods);
  } else {
    for (const KeyName& kn : keyNames())
      if (lower(kn.name) == n) {
        out = InputBind::key(kn.code, mods);
        break;
      }
    if (out.empty()) return false;
  }
  return true;
}

bool groupsOverlap(ActionGroup a, ActionGroup b) {
  if (a == b || a == ActionGroup::General || b == ActionGroup::General) return true;
  // Vehicles stand alone; everything else can be on together (creative: walking, holding a part, orbiting, editing).
  return a != ActionGroup::Vehicle && b != ActionGroup::Vehicle;
}

namespace {
bool isOverlay(ActionGroup g) { return g == ActionGroup::Building || g == ActionGroup::Orbit; }
}  // namespace

std::vector<Act> clashes(const Bindings& bs, Act a, const InputBind& b) {
  std::vector<Act> out;
  if (b.empty()) return out;
  const ActionInfo& ai = actionInfo(a);
  for (const ActionInfo& o : table()) {
    if (o.act == a || !groupsOverlap(ai.group, o.group)) continue;
    // Building and the Orbit camera take over the On foot actions that don't stay on.
    if ((ai.group == ActionGroup::OnFoot && isOverlay(o.group)) || (o.group == ActionGroup::OnFoot && isOverlay(ai.group))) {
      const ActionInfo& foot = ai.group == ActionGroup::OnFoot ? ai : o;
      if (!foot.staysOn) continue;
    }
    const auto& s = bs[o.act];
    if (s[0] == b || s[1] == b) out.push_back(o.act);
  }
  return out;
}

std::vector<BindingText> changedBindings(const Bindings& bs) {
  std::vector<BindingText> out;
  for (const ActionInfo& i : table())
    if (!i.fixed && !bs.isDefault(i.act)) out.push_back({i.id, bindText(bs[i.act][0]), bindText(bs[i.act][1])});
  return out;
}

void applyBindingText(Bindings& bs, const std::vector<BindingText>& rows) {
  for (const BindingText& r : rows) {
    const ActionInfo* i = findAction(r.id);
    if (!i || i->fixed) continue;
    InputBind m, s;
    if (!parseBind(r.main, m) || !parseBind(r.second, s)) continue;
    bs[i->act] = {m, s};
  }
}

bool actionMatches(const Bindings& bs, Act a, std::string_view query) {
  const std::vector<std::string> q = words(query);
  if (q.empty()) return true;
  const ActionInfo& i = actionInfo(a);
  const std::vector<std::string> text = words(std::string(i.name) + " " + groupName(i.group) + " " + i.section);
  const std::vector<std::string> keyWords = words(bindText(bs[a][0]) + " " + bindText(bs[a][1]));
  for (const std::string& w : q) {
    // A word of the action's name, group or section starting with it, or a whole word of one of its keys.
    const bool inText = std::any_of(text.begin(), text.end(), [&](const std::string& t) { return t.rfind(w, 0) == 0; });
    const bool inKeys = std::find(keyWords.begin(), keyWords.end(), w) != keyWords.end();
    if (!inText && !inKeys) return false;
  }
  return true;
}

std::string actionKeys(const Bindings& bs, Act a) {
  const std::string m = bindText(bs[a][0]), s = bindText(bs[a][1]);
  if (m.empty() && s.empty()) return "unbound";
  if (m.empty()) return s;
  if (s.empty()) return m;
  return m + " / " + s;
}

}  // namespace pb
