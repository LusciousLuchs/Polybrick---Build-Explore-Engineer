#include "app/SettingsWindow.hpp"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <vector>

#include "app/ControlsInput.hpp"
#include "compat/raylib.hpp"
#include "imgui.h"

using namespace foundry::compat;

namespace pb {

namespace {

SettingsPage page_ = SettingsPage::Gameplay;
BindRecorder recorder_;
char search_[64] = "";
int groupFilter_ = 0;  // 0 = all, else ActionGroup + 1
std::string bindNote_;  // what the last change did ("Jump now shares Space with Sprint")

const char* kPageNames[] = {"Gameplay", "Controls", "Display", "Graphics", "Interface", "System"};
constexpr int kPageCount = 6;

void tip(const char* text) {
  if (text && *text && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", text);
}

// A combo over a list of labels; true if it changed.
bool comboIndex(const char* label, int& cur, const char* const* labels, int n) { return ImGui::Combo(label, &cur, labels, n); }

bool holdToggle(const char* label, bool& toggle) {
  int cur = toggle ? 1 : 0;
  const char* modes[] = {"Hold", "Toggle"};
  if (!comboIndex(label, cur, modes, 2)) return false;
  toggle = cur == 1;
  return true;
}

// ---- Pages -------------------------------------------------------------------------------------------------------------

bool pageGameplay(Settings& s) {
  bool ch = false;
  ImGui::SeparatorText("Moving");
  ch |= ImGui::Checkbox("Head bob", &s.headBob);
  tip("The view rises and falls a little as you walk. Turn it off if it makes you feel unwell.");
  ch |= holdToggle("Sprint", s.sprintToggle);
  tip("Hold: sprint while the key is down. Toggle: press once to start, again to stop.");
  ch |= holdToggle("Sneak", s.sneakToggle);

  ImGui::SeparatorText("Survival");
  ch |= ImGui::Checkbox("Pause when the game isn't the active window", &s.pauseWhenUnfocused);
  ch |= ImGui::Checkbox("Show what you aim at", &s.showAimText);
  tip("The name of the tree, rock, animal or part under the crosshair, and why you can't work it. Animals say whether "
      "they're enemies or neutral, and how to tame them.");
  ch |= ImGui::Checkbox("Show your animals' names", &s.showAnimalNames);
  tip("A name over each animal you've tamed, so you can find them.");
  ch |= ImGui::SliderFloat("Messages stay for", &s.messageSeconds, 2.0f, 20.0f, "%.0f s");
  {
    const char* blood[] = {"off", "stylized", "full"};
    const char* labels[] = {"Off", "Stylised", "Full"};
    int cur = 1;
    for (int i = 0; i < 3; ++i)
      if (s.bloodEffects == blood[i]) cur = i;
    if (comboIndex("Blood effects", cur, labels, 3)) {
      s.bloodEffects = blood[cur];
      ch = true;
    }
    tip("Off: dust and chips only. Stylised: a few drops and small marks. Full: more of both, and they last longer.");
  }

  ImGui::SeparatorText("Saving");
  ch |= ImGui::SliderInt("Autosave every", &s.autosaveMinutes, 0, 30, s.autosaveMinutes == 0 ? "Off" : "%d min");
  return ch;
}

// One binding button. Returns true if it changed the bindings.
bool bindButton(Settings& s, Act a, int slot, float width) {
  const ActionInfo& ai = actionInfo(a);
  const InputBind& b = s.controls[a][std::size_t(slot)];
  const bool recording = recorder_.active() && recorder_.action() == a && recorder_.slot() == slot;
  const std::vector<Act> clash = clashes(s.controls, a, b);
  std::string label = recording ? "Press a key..." : b.empty() ? "-" : bindText(b);
  label += "##" + std::string(ai.id) + (slot ? "_2" : "_1");
  if (!clash.empty()) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.42f, 0.36f, 1.0f));
  ImGui::BeginDisabled(ai.fixed);
  const bool clicked = ImGui::Button(label.c_str(), ImVec2(width, 0));
  ImGui::EndDisabled();
  if (!clash.empty()) ImGui::PopStyleColor();
  bool ch = false;
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
    std::string t = ai.fixed ? "This one can't be changed." : "Click to change. Right-click to clear.";
    if (!clash.empty()) {
      t += "\n\nAlso used by:";
      for (Act c : clash) t += std::string("\n  ") + actionInfo(c).name + " (" + groupName(actionInfo(c).group) + ")";
    }
    ImGui::SetTooltip("%s", t.c_str());
  }
  if (clicked && !ai.fixed) recorder_.start(a, slot);
  if (!ai.fixed && !b.empty() && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
    s.controls[a][std::size_t(slot)] = {};
    bindNote_ = std::string(ai.name) + ": cleared.";
    ch = true;
  }
  return ch;
}

bool pageControls(Settings& s) {
  bool ch = false;
  const float sc = s.uiScale;
  ImGui::SeparatorText("Mouse");
  ch |= ImGui::SliderFloat("Mouse look speed", &s.mouseSensitivity, 0.1f, 5.0f, "%.2f");
  ch |= ImGui::Checkbox("Invert up/down", &s.invertY);
  ch |= holdToggle("Sprint", s.sprintToggle);
  ch |= holdToggle("Sneak", s.sneakToggle);
  if (ImGui::TreeNode("Creative editor camera")) {
    ch |= ImGui::SliderFloat("Turn speed", &s.orbitSpeed, 0.1f, 5.0f, "%.1f");
    ch |= ImGui::SliderFloat("Slide speed", &s.panSpeed, 0.1f, 5.0f, "%.1f");
    ch |= ImGui::SliderFloat("Zoom speed", &s.zoomSpeed, 0.1f, 5.0f, "%.1f");
    ImGui::TreePop();
  }

  ImGui::SeparatorText("Keys and buttons");
  ImGui::SetNextItemWidth(260 * sc);
  ImGui::InputTextWithHint("##search", "Search actions or keys: jump, shift, steer...", search_, sizeof search_);
  ImGui::SameLine();
  if (ImGui::Button("Clear##search")) search_[0] = 0;
  ImGui::SameLine();
  {
    const char* groups[kActionGroupCount + 1] = {"All"};
    for (int g = 0; g < kActionGroupCount; ++g) groups[g + 1] = groupName(ActionGroup(g));
    ImGui::SetNextItemWidth(150 * sc);
    ImGui::Combo("##group", &groupFilter_, groups, kActionGroupCount + 1);
  }
  int clashing = 0;
  for (int i = 0; i < kActionCount; ++i)
    for (const InputBind& b : s.controls[Act(i)]) clashing += !clashes(s.controls, Act(i), b).empty();
  if (clashing > 0)
    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "Some keys do two things at once (in red). Hover one to see what else uses it.");
  if (!bindNote_.empty()) ImGui::TextDisabled("%s", bindNote_.c_str());

  // A table per group: its sections, and the actions that match the search.
  const float bw = 150 * sc;
  int shown = 0;
  for (int g = 0; g < kActionGroupCount; ++g) {
    if (groupFilter_ != 0 && groupFilter_ != g + 1) continue;
    const ActionGroup group = ActionGroup(g);
    std::vector<Act> rows;
    for (int i = 0; i < kActionCount; ++i)
      if (actionInfo(Act(i)).group == group && actionMatches(s.controls, Act(i), search_)) rows.push_back(Act(i));
    if (rows.empty()) continue;
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.82f, 0.35f, 1.0f));
    ImGui::TextUnformatted(groupName(group));
    ImGui::PopStyleColor();
    bool groupDefault = true;
    for (Act a : rows) groupDefault &= s.controls.isDefault(a);
    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::CalcTextSize("Reset all").x -
                    ImGui::GetStyle().FramePadding.x * 2 - (ImGui::GetCursorPosX() - ImGui::GetCursorStartPos().x));
    ImGui::PushID(g);
    ImGui::BeginDisabled(groupDefault);
    if (ImGui::SmallButton("Reset all")) {
      for (Act a : rows) s.controls.reset(a);
      bindNote_ = std::string(groupName(group)) + ": back to the default keys.";
      ch = true;
    }
    ImGui::EndDisabled();
    tip("Puts these keys back to the defaults.");
    ImGui::PopID();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", groupHelp(group));
    ImGui::PopStyleColor();
    if (!ImGui::BeginTable(groupName(group), 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit))
      continue;
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Main", ImGuiTableColumnFlags_WidthFixed, bw);
    ImGui::TableSetupColumn("Second", ImGuiTableColumnFlags_WidthFixed, bw);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Reset").x + 16 * sc);
    const char* section = nullptr;
    for (Act a : rows) {
      const ActionInfo& ai = actionInfo(a);
      if (*ai.section && (!section || std::string(section) != ai.section)) {
        section = ai.section;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextDisabled("%s", section);
      }
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::AlignTextToFramePadding();
      ImGui::Text("  %s", ai.name);
      tip(ai.help);
      ImGui::TableSetColumnIndex(1);
      ch |= bindButton(s, a, 0, bw);
      ImGui::TableSetColumnIndex(2);
      ch |= bindButton(s, a, 1, bw);
      ImGui::TableSetColumnIndex(3);
      if (!s.controls.isDefault(a) && !ai.fixed) {
        ImGui::PushID(ai.id);
        if (ImGui::SmallButton("Reset")) {
          s.controls.reset(a);
          bindNote_ = std::string(ai.name) + ": " + actionKeys(s.controls, a) + " again.";
          ch = true;
        }
        ImGui::PopID();
        tip(("Default: " + actionKeys(Bindings{}, a)).c_str());
      }
      ++shown;
    }
    ImGui::EndTable();
  }
  if (shown == 0) ImGui::TextDisabled("No action or key matches \"%s\".", search_);

  // Waiting for a key.
  if (recorder_.active() && !ImGui::IsPopupOpen("Change key")) ImGui::OpenPopup("Change key");
  if (ImGui::BeginPopupModal("Change key", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
    const ActionInfo& ai = actionInfo(recorder_.action());
    ImGui::Text("%s  (%s, %s)", ai.name, groupName(ai.group), recorder_.slot() ? "second" : "main");
    ImGui::Spacing();
    ImGui::TextUnformatted("Press a key, a mouse button or turn the wheel.");
    ImGui::TextDisabled("Hold Ctrl, Shift or Alt with a key to bind them together. Esc cancels.");
    InputBind got;
    bool cancelled = false;
    if (recorder_.poll(got, cancelled)) {
      if (got.kind == InputBind::WheelUp || got.kind == InputBind::WheelDown) got.mods = 0;
      auto& slots = s.controls[ai.act];
      // The same input in the other slot: move it rather than have it twice.
      if (slots[std::size_t(1 - recorder_.slot())] == got) slots[std::size_t(1 - recorder_.slot())] = {};
      slots[std::size_t(recorder_.slot())] = got;
      const std::vector<Act> c = clashes(s.controls, ai.act, got);
      bindNote_ = std::string(ai.name) + ": " + bindText(got) + ".";
      if (!c.empty()) bindNote_ += std::string(" Also used by ") + actionInfo(c[0]).name + " (" + groupName(actionInfo(c[0]).group) + "): change one of them.";
      ch = true;
    }
    if (!recorder_.active() || cancelled) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  noteBindingCapture(recorder_.active());
  return ch;
}

bool pageDisplay(Settings& s) {
  bool ch = false;
  ImGui::SeparatorText("Window");
  if (ImGui::Checkbox("Full screen", &s.fullscreen)) {
    ch = true;
    if (s.fullscreen != IsWindowFullscreen()) ToggleFullscreen();
  }
  tip("Also F11 (Settings > Controls > General).");
  {
    int cur = -1;
    for (int i = 0; i < kWindowSizeCount; ++i)
      if (s.windowWidth == kWindowSizes[i][0] && s.windowHeight == kWindowSizes[i][1]) cur = i;
    char preview[32];
    std::snprintf(preview, sizeof preview, "%d x %d", s.windowWidth, s.windowHeight);
    ImGui::BeginDisabled(s.fullscreen);
    if (ImGui::BeginCombo("Window size", preview)) {
      for (int i = 0; i < kWindowSizeCount; ++i) {
        char l[32];
        std::snprintf(l, sizeof l, "%d x %d", kWindowSizes[i][0], kWindowSizes[i][1]);
        if (ImGui::Selectable(l, i == cur)) {
          s.windowWidth = kWindowSizes[i][0];
          s.windowHeight = kWindowSizes[i][1];
          SetWindowSize(s.windowWidth, s.windowHeight);
          ch = true;
        }
      }
      ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    tip("You can also drag the window's edges.");
  }
  ch |= ImGui::Checkbox("V-sync (after restart)", &s.vsync);
  tip("Matches frames to your screen's refresh rate: no tearing, a little more input delay.");
  if (ImGui::SliderInt("Frame limit", &s.fpsLimit, 0, 500, s.fpsLimit == 0 ? "No limit" : "%d fps")) {
    ch = true;
    SetTargetFPS(s.fpsLimit);
  }
  ImGui::SeparatorText("View");
  ch |= ImGui::SliderFloat("Field of view", &s.fov, 30.0f, 100.0f, "%.0f deg");
  tip("How wide you see, measured top to bottom. Wider shows more but makes things look smaller.");

  ImGui::SeparatorText("Graphics card");
  {
    const char* ids[] = {"auto", "vulkan", "d3d12", "d3d11", "opengl"};
    const char* labels[] = {"Automatic", "Vulkan", "Direct3D 12", "Direct3D 11", "OpenGL"};
    int cur = 0;
    for (int i = 0; i < 5; ++i)
      if (s.graphicsApi == ids[i]) cur = i;
    if (comboIndex("Graphics API (after restart)", cur, labels, 5)) {
      s.graphicsApi = ids[cur];
      ch = true;
    }
    tip("Automatic tries Vulkan, then Direct3D 12, Direct3D 11 and OpenGL.\n"
        "Pick another one if the game looks wrong or runs slowly on your PC.");
    ImGui::TextDisabled("Running on %s, %s", GetGraphicsApiName(), GetGraphicsDeviceName());
  }
  return ch;
}

bool pageGraphics(Settings& s) {
  bool ch = false;
  ImGui::SeparatorText("Quality");
  {
    int cur = qualityOf(s);
    if (cur < 0) cur = kQualityCount;  // Custom
    const char* labels[kQualityCount + 1];
    for (int i = 0; i < kQualityCount; ++i) labels[i] = kQualityPresets[i].name;
    labels[kQualityCount] = "Custom";
    if (comboIndex("Graphics quality", cur, labels, kQualityCount + 1) && cur < kQualityCount) {
      applyQuality(s, kQualityPresets[cur].id);
      ch = true;
    }
    tip("Low suits older laptops and integrated graphics; Ultra, a recent graphics card.\n"
        "It sets the three settings below it.");
  }
  {
    int pct = int(std::lround(s.renderScale * 100));
    if (ImGui::SliderInt("3D resolution", &pct, 50, 100, "%d%%")) {
      s.renderScale = float(pct) / 100.0f;
      ch = true;
    }
    tip("Draws the world at a lower resolution and stretches it to the window.\n"
        "The biggest saving on a slow graphics chip; the interface stays sharp.");
  }
  {
    // In chunks (32 studs, 9.6 m across), stored in metres.
    constexpr float kChunk = 9.6f;
    int chunks = int(std::lround(s.terrainDistance / kChunk));
    char label[48];
    std::snprintf(label, sizeof label, "%%d chunks (%.0f m)", float(chunks) * kChunk);
    if (ImGui::SliderInt("Render distance", &chunks, 4, 50, label)) {
      s.terrainDistance = float(chunks) * kChunk;
      ch = true;
    }
    tip("How much of the world round you is loaded and drawn in survival: the ground, trees, rocks and animals.\n"
        "Lower it on a slow computer. Fog closes in at the edge. Ground further off is let go from memory.");
  }
  ch |= ImGui::SliderFloat("Detail distance", &s.detailDistance, 5.0f, 200.0f, "%.0f m");
  tip("Nearer than this, trees, rocks and parts are drawn with every stud.");
  {
    const char* labels[3] = {"Off", "Short (25 m)", "Long (50 m)"};
    ch |= comboIndex("Sun shadows", s.sunShadows, labels, 3);
    tip("Shadows from the sun (and a bright moon) round you: trees, rocks, animals, boats and what you build.\n"
        "Long reaches further; Short is sharper and quicker; Off saves the most on a slow graphics chip.");
  }

  ImGui::SeparatorText("World");
  ch |= ImGui::SliderFloat("Animal distance", &s.animalDistance, 40.0f, 250.0f, "%.0f m");
  tip("Animals further away aren't drawn. They still live, move and hunt.");
  ch |= ImGui::SliderFloat("Brightness", &s.brightness, 0.5f, 2.0f, "%.2f");
  tip("Lifts shadows and nights in survival. Daylight barely changes.");
  ch |= ImGui::SliderFloat("Building view distance", &s.viewDistance, 50.0f, 2000.0f, "%.0f m");
  tip("Creative editor: where the fog is thickest.");
  ch |= ImGui::Checkbox("Studded ground (creative editor)", &s.showStudGrid);
  return ch;
}

bool pageInterface(Settings& s) {
  bool ch = false;
  ImGui::SeparatorText("Size");
  ch |= ImGui::SliderFloat("Interface size", &s.uiScale, 0.75f, 2.5f, "%.2f");
  tip("Text, windows and the hotbar.");

  ImGui::SeparatorText("Crosshair");
  ch |= ImGui::Checkbox("Show the crosshair", &s.showCrosshair);
  ImGui::BeginDisabled(!s.showCrosshair);
  ch |= ImGui::SliderFloat("Crosshair size", &s.crosshairSize, 0.5f, 2.5f, "%.1f");
  {
    const char* labels[kCrosshairColourCount];
    for (int i = 0; i < kCrosshairColourCount; ++i) labels[i] = kCrosshairColours[i].name;
    ch |= comboIndex("Crosshair colour", s.crosshairColour, labels, kCrosshairColourCount);
  }
  ImGui::EndDisabled();
  ch |= ImGui::Checkbox("Hit marker", &s.showHitMarker);
  tip("A cross over the crosshair when a blow lands.");
  ch |= ImGui::Checkbox("Show what's in your hand", &s.showHeldItem);
  tip("Your tool or weapon, drawn at the bottom right, with its swing.");

  ImGui::SeparatorText("Feedback");
  {
    int pct = int(std::lround(s.hurtFlash * 100));
    if (ImGui::SliderInt("Hurt flash", &pct, 0, 100, pct == 0 ? "Off" : "%d%%")) {
      s.hurtFlash = float(pct) / 100.0f;
      ch = true;
    }
    tip("The red edge of the screen when you're hurt, strongest on the side the blow came from.");
  }
  ch |= ImGui::Checkbox("Show frame rate", &s.showFps);
  tip("In the top right corner. F3 shows much more.");
  ch |= ImGui::Checkbox("Show position and heading", &s.showPosition);
  tip("Survival: where you are, in metres, and which way you face.");
  return ch;
}

bool pageSystem(Settings& s, const Updater& updater, const std::string& file) {
  bool ch = false;
  ImGui::SeparatorText("Updates");
  ch |= ImGui::Checkbox("Check for updates at start-up", &s.checkForUpdates);
  ImGui::TextDisabled("%s", updater.message().empty() ? "Not checked yet." : updater.message().c_str());
  ImGui::SeparatorText("Multiplayer");
  {
    char name[33];
    std::snprintf(name, sizeof name, "%s", s.playerName.c_str());
    if (ImGui::InputText("Player name", name, sizeof name)) {
      s.playerName = name;
      ch = true;
    }
  }
  ImGui::SeparatorText("Files");
  ImGui::TextDisabled("Settings are kept in");
  ImGui::TextWrapped("%s", file.c_str());
  return ch;
}

// Resets the settings a page shows, keeping the rest.
void resetPage(Settings& s, SettingsPage p) {
  const Settings d;
  switch (p) {
    case SettingsPage::Gameplay:
      s.headBob = d.headBob;
      s.sprintToggle = d.sprintToggle;
      s.sneakToggle = d.sneakToggle;
      s.pauseWhenUnfocused = d.pauseWhenUnfocused;
      s.showAimText = d.showAimText;
      s.showAnimalNames = d.showAnimalNames;
      s.messageSeconds = d.messageSeconds;
      s.bloodEffects = d.bloodEffects;
      s.autosaveMinutes = d.autosaveMinutes;
      break;
    case SettingsPage::Controls:
      s.mouseSensitivity = d.mouseSensitivity;
      s.invertY = d.invertY;
      s.sprintToggle = d.sprintToggle;
      s.sneakToggle = d.sneakToggle;
      s.orbitSpeed = d.orbitSpeed;
      s.panSpeed = d.panSpeed;
      s.zoomSpeed = d.zoomSpeed;
      s.controls = d.controls;
      bindNote_ = "Every key is back to its default.";
      break;
    case SettingsPage::Display:
      if (s.fullscreen != d.fullscreen) ToggleFullscreen();
      s.fullscreen = d.fullscreen;
      s.vsync = d.vsync;
      s.fpsLimit = d.fpsLimit;
      SetTargetFPS(s.fpsLimit);
      s.fov = d.fov;
      s.graphicsApi = d.graphicsApi;
      break;
    case SettingsPage::Graphics:
      s.renderScale = d.renderScale;
      s.terrainDistance = d.terrainDistance;
      s.detailDistance = d.detailDistance;
      s.animalDistance = d.animalDistance;
      s.brightness = d.brightness;
      s.sunShadows = d.sunShadows;
      s.viewDistance = d.viewDistance;
      s.showStudGrid = d.showStudGrid;
      break;
    case SettingsPage::Interface:
      s.uiScale = d.uiScale;
      s.showCrosshair = d.showCrosshair;
      s.crosshairSize = d.crosshairSize;
      s.crosshairColour = d.crosshairColour;
      s.showHitMarker = d.showHitMarker;
      s.showHeldItem = d.showHeldItem;
      s.hurtFlash = d.hurtFlash;
      s.showFps = d.showFps;
      s.showPosition = d.showPosition;
      break;
    case SettingsPage::System:
      s.checkForUpdates = d.checkForUpdates;
      s.playerName = d.playerName;
      break;
  }
}

}  // namespace

void showSettingsPage(SettingsPage p) { page_ = p; }
void setControlsSearch(const char* text) { std::snprintf(search_, sizeof search_, "%s", text); }

bool drawSettingsWindow(Settings& s, bool* open, bool& changed, const Updater& updater, const std::string& file,
                        std::string& error) {
  if (*open) {
    const float sc = s.uiScale;
    ImGui::SetNextWindowSize(ImVec2(860 * sc, 600 * sc), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(620 * sc, 400 * sc), ImVec2(4000, 4000));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.98f);
    if (ImGui::Begin("Settings", open, ImGuiWindowFlags_NoCollapse)) {
      bool ch = false;
      const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
      // Pages down the left.
      ImGui::BeginChild("pages", ImVec2(150 * sc, -footer), ImGuiChildFlags_Borders);
      for (int i = 0; i < kPageCount; ++i)
        if (ImGui::Selectable(kPageNames[i], int(page_) == i, 0, ImVec2(0, 26 * sc))) {
          page_ = SettingsPage(i);
          recorder_.cancel();
        }
      ImGui::EndChild();
      ImGui::SameLine();
      ImGui::BeginChild("page", ImVec2(0, -footer), ImGuiChildFlags_Borders);
      ImGui::PushItemWidth(-260 * sc);
      switch (page_) {
        case SettingsPage::Gameplay: ch |= pageGameplay(s); break;
        case SettingsPage::Controls: ch |= pageControls(s); break;
        case SettingsPage::Display: ch |= pageDisplay(s); break;
        case SettingsPage::Graphics: ch |= pageGraphics(s); break;
        case SettingsPage::Interface: ch |= pageInterface(s); break;
        case SettingsPage::System: ch |= pageSystem(s, updater, file); break;
      }
      ImGui::PopItemWidth();
      ImGui::EndChild();
      if (page_ != SettingsPage::Controls) noteBindingCapture(false);

      ImGui::Separator();
      if (ImGui::Button("Reset this page")) {
        resetPage(s, page_);
        ch = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("Reset everything")) ImGui::OpenPopup("Reset everything?");
      if (ImGui::BeginPopupModal("Reset everything?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Every setting and every key goes back to its default.");
        if (ImGui::Button("Reset everything")) {
          const bool fs = s.fullscreen;
          const std::string last = s.lastWorld;
          s = Settings{};
          s.lastWorld = last;
          if (fs != s.fullscreen) ToggleFullscreen();
          SetTargetFPS(s.fpsLimit);
          bindNote_.clear();
          ch = true;
          ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
      }
      ImGui::SameLine(ImGui::GetContentRegionMax().x - 80 * sc);
      if (ImGui::Button("Close", ImVec2(80 * sc, 0))) *open = false;
      if (ch) {
        clampSettings(s);
        changed = true;
      }
    }
    ImGui::End();
  }
  if (!*open) {
    recorder_.cancel();
    noteBindingCapture(false);
  }
  // Save when the window closes (not on every slider step).
  if (!*open && changed) {
    changed = false;
    return saveSettings(file, s, error);
  }
  return true;
}

bool drawControlsHelp(const Settings& s, bool* open, std::initializer_list<ActionGroup> groups, bool (*show)(Act),
                      const char* footer) {
  const float sc = s.uiScale;
  ImGui::SetNextWindowPos(ImVec2(float(GetScreenWidth()) - 20, 60 * sc), ImGuiCond_Appearing, ImVec2(1, 0));
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, float(GetScreenHeight()) - 100 * sc));
  bool change = false;
  if (ImGui::Begin("Controls", open, ImGuiWindowFlags_AlwaysAutoResize)) {
    for (ActionGroup g : groups) {
      ImGui::SeparatorText(groupName(g));
      if (ImGui::BeginTable(groupName(g), 2)) {
        for (int i = 0; i < kActionCount; ++i) {
          const ActionInfo& a = actionInfo(Act(i));
          if (a.group != g || (show && !show(a.act))) continue;
          // Hotbar slots: one row.
          if (a.act > Act::Slot1 && a.act <= Act::Slot9) continue;
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          if (a.act == Act::Slot1) {
            std::string keys;
            for (int k = 0; k < 9; ++k) keys += (k ? " " : "") + bindText(s.controls[Act(int(Act::Slot1) + k)][0]);
            ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", keys.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("Hotbar slots");
            continue;
          }
          ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", actionKeys(s.controls, a.act).c_str());
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(a.name);
        }
        if (g == ActionGroup::OnFoot) {
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "Mouse");
          ImGui::TableNextColumn();
          ImGui::TextUnformatted("Look around");
        }
        ImGui::EndTable();
      }
    }
    ImGui::Separator();
    if (ImGui::Button("Change keys...")) {
      showSettingsPage(SettingsPage::Controls);
      change = true;
    }
    if (footer && *footer) {
      ImGui::Separator();
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 480 * sc);
      ImGui::TextUnformatted(footer);
      ImGui::PopTextWrapPos();
    }
  }
  ImGui::End();
  return change;
}

void drawFpsCorner(const Settings& s, float top) {
  if (!s.showFps) return;
  char t[32];
  std::snprintf(t, sizeof t, "%d fps", GetFPS());
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const ImVec2 sz = ImGui::CalcTextSize(t);
  const float x = float(GetScreenWidth()) - sz.x - 10, y = top;
  dl->AddRectFilled(ImVec2(x - 6, y - 3), ImVec2(x + sz.x + 6, y + sz.y + 3), IM_COL32(0, 0, 0, 130), 4);
  dl->AddText(ImVec2(x, y), IM_COL32(255, 255, 255, 230), t);
}

}  // namespace pb
