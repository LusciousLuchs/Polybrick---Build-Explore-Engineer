#include "game/MainMenu.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <random>

#include "app/SettingsWindow.hpp"
#include "compat/raylib.hpp"
#include "core/util/Utf8Path.hpp"
#include "imgui.h"

using namespace foundry::compat;
namespace fs = std::filesystem;

namespace pb {

namespace {

std::uint64_t seedFromText(const std::string& s) {
  if (s.empty()) {
    std::random_device rd;
    return (std::uint64_t(rd()) << 32 | rd()) % 1000000000000ull;
  }
  // Numbers are used as they are; words are hashed, so "volcano" is always the same world.
  bool digits = std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
  if (digits && s.size() <= 18) return std::stoull(s);
  std::uint64_t h = 1469598103934665603ull;
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  return h % 1000000000000ull;
}


}  // namespace

MainMenu::MainMenu(Settings& settings, Updater& updater, std::string worldsDir, std::string settingsFile,
                   bool survivalReady, std::string survivalError)
    : settings_(settings),
      updater_(updater),
      worldsDir_(std::move(worldsDir)),
      settingsFile_(std::move(settingsFile)),
      survivalReady_(survivalReady),
      survivalError_(std::move(survivalError)) {
  refresh();
}

void MainMenu::refresh() {
  worlds_.clear();
  std::error_code ec;
  if (!fs::is_directory(u8path(worldsDir_), ec)) return;
  for (const fs::directory_entry& e : fs::directory_iterator(u8path(worldsDir_), ec)) {
    if (!e.is_directory(ec)) continue;
    Entry w;
    w.dir = u8string(e.path());
    w.folder = u8string(e.path().filename());
    std::string err;
    if (!survival::SurvivalWorld::readInfo(w.dir, w.info, &w.time, err)) continue;
    const auto mt = fs::last_write_time(e.path() / "world.json", ec);
    if (!ec) {
      const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
          mt - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
      const std::time_t t = std::chrono::system_clock::to_time_t(sys);
      char b[32];
      std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", std::localtime(&t));
      w.modified = b;
    }
    worlds_.push_back(std::move(w));
  }
  std::sort(worlds_.begin(), worlds_.end(), [](const Entry& a, const Entry& b) { return a.modified > b.modified; });
}

std::string MainMenu::folderFor(const std::string& worldsDir, const std::string& name) {
  std::string base;
  for (unsigned char c : name) {
    if (std::isalnum(c) || c == '-' || c == '_') base += char(c);
    else if (c == ' ' && !base.empty() && base.back() != '_') base += '_';
    else if (c >= 0x80) base += char(c);  // keep letters from other alphabets (UTF-8 bytes)
  }
  while (!base.empty() && base.back() == '_') base.pop_back();
  if (base.empty()) base = "world";
  if (base.size() > 40) base.resize(40);
  std::string out = base;
  std::error_code ec;
  for (int i = 2; fs::exists(u8path(worldsDir) / u8path(out), ec); ++i) out = base + "_" + std::to_string(i);
  return u8string(u8path(worldsDir) / u8path(out));
}

void MainMenu::drawBackground() {
  const int W = GetScreenWidth(), H = GetScreenHeight();
  DrawRectangleGradientV(0, 0, W, H, Color{118, 176, 228, 255}, Color{214, 232, 244, 255});
  // Rolling brick hills, far (light, tall) to near (dark, low), each drifting at its own speed.
  for (int layer = 0; layer < 3; ++layer) {
    const Color c = layer == 0 ? Color{150, 196, 126, 255} : layer == 1 ? Color{104, 164, 86, 255} : Color{70, 128, 60, 255};
    const int step = 28 - layer * 6;
    const float scroll = time_ * (6.0f + layer * 12.0f);
    const float off = std::fmod(scroll, float(step));
    for (int x = -step; x < W + step; x += step) {
      const float wx = x + scroll - off;  // the column's place in the world: fixed while it scrolls by
      const float h = H * (0.40f - 0.09f * layer) + std::sin(wx * 0.006f + layer * 1.7f) * 44 + std::sin(wx * 0.017f + layer * 2) * 18;
      const int hs = int(h / 8) * 8;  // in plate steps
      const int xi = int(std::floor(x - off));
      DrawRectangle(xi, H - hs, step + 1, hs, c);
      DrawRectangle(xi, H - hs, step + 1, 3, Color{255, 255, 255, 46});
    }
  }
}

void MainMenu::drawUpdate(Action& a) {
  // A new version, shown at the top of the menu: download it, watch it come, install it. The game quits for the
  // install (a small script waits for it to close, puts the new files in place and starts it again).
  using S = Updater::State;
  const S st = updater_.state();
  const ReleaseInfo info = updater_.latest();
  const bool failed = updater_.failedUpdating();  // the download or the install went wrong (not just the check)
  if (st != S::Available && st != S::Downloading && st != S::Ready && !failed) return;
  const float s = settings_.uiScale;
  const ImVec4 accent(0.16f, 0.52f, 0.30f, 1), accentHover(0.20f, 0.62f, 0.36f, 1), accentActive(0.12f, 0.42f, 0.24f, 1);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.22f, 0.16f, 0.85f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.30f, 0.70f, 0.45f, 0.9f));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4 * s);
  ImGui::BeginChild("##update", ImVec2(-1, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
  ImGui::Text("PolyBrick %s is out", info.version.c_str());
  ImGui::SameLine();
  ImGui::TextDisabled("(you have %s)", updater_.currentVersion().c_str());
  if (!updater_.installNote().empty() && !failed) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(ImVec4(1, 0.6f, 0.5f, 1), "%s", updater_.installNote().c_str());
    ImGui::PopTextWrapPos();
  }
  const ImVec2 bw(-1, 36 * s);
  ImGui::PushStyleColor(ImGuiCol_Button, accent);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accentHover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, accentActive);
  if (st == S::Available) {
    if (ImGui::Button("Download update", bw)) updater_.downloadAsync();
  } else if (st == S::Downloading) {
    char label[48];
    std::snprintf(label, sizeof label, "Downloading... %d%%", int(updater_.progress() * 100));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, accent);
    ImGui::ProgressBar(updater_.progress(), bw, label);
    ImGui::PopStyleColor();
  } else if (st == S::Ready) {
    if (ImGui::Button("Install and restart", bw)) {
      // The install script waits for the game to close. If it can't start, the panel says why.
      if (updater_.installAndRestart()) a = Action::Quit;
    }
  } else {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(ImVec4(1, 0.6f, 0.5f, 1), "%s", updater_.message().c_str());
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Try again", bw)) updater_.downloadAsync();
  }
  ImGui::PopStyleColor(3);
  if (!info.pageUrl.empty() && ImGui::SmallButton("What's new")) OpenURL(info.pageUrl.c_str());
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(2);
  ImGui::Spacing();
}

MainMenu::Action MainMenu::draw() {
  time_ += GetFrameTime();
  Action a = Action::None;
  drawBackground();
  const float s = settings_.uiScale;

  // Title.
  {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float W = float(GetScreenWidth());
    const float big = 72 * s;
    const char* title = "PolyBrick";
    const ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(big, 1e9f, 0, title);
    const ImVec2 p((W - sz.x) / 2, 60 * s);
    dl->AddText(ImGui::GetFont(), big, ImVec2(p.x + 4, p.y + 4), IM_COL32(0, 0, 0, 60), title);
    dl->AddText(ImGui::GetFont(), big, p, IM_COL32(255, 255, 255, 255), title);
    const char* tag = "Build. Explore. Engineer.";
    const float mid = 24 * s;
    const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(mid, 1e9f, 0, tag);
    dl->AddText(ImGui::GetFont(), mid, ImVec2((W - ts.x) / 2, p.y + sz.y + 6), IM_COL32(255, 255, 255, 220), tag);
    const std::string ver = "Version " + updater_.currentVersion();
    dl->AddText(ImVec2(10, float(GetScreenHeight()) - ImGui::GetFontSize() - 8), IM_COL32(255, 255, 255, 200), ver.c_str());
    const char* by = "OAB Foundry";
    dl->AddText(ImVec2(W - ImGui::CalcTextSize(by).x - 10, float(GetScreenHeight()) - ImGui::GetFontSize() - 8),
                IM_COL32(255, 255, 255, 200), by);
  }

  ImGui::SetNextWindowPos(ImVec2(float(GetScreenWidth()) / 2, float(GetScreenHeight()) * 0.58f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  const ImGuiWindowFlags fl = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                              ImGuiWindowFlags_AlwaysAutoResize;
  if (page_ == Page::Main) {
    ImGui::SetNextWindowSize(ImVec2(340 * s, 0));
    ImGui::Begin("##main", nullptr, fl | ImGuiWindowFlags_NoTitleBar);
    drawUpdate(a);
    const ImVec2 bw(-1, 44 * s);
    const Entry* last = nullptr;
    for (const Entry& w : worlds_)
      if (w.folder == settings_.lastWorld) last = &w;
    ImGui::BeginDisabled(!survivalReady_ || !last);
    if (ImGui::Button(last ? ("Continue: " + last->info.name).c_str() : "Continue", bw)) {
      chosenDir_ = last->dir;
      a = Action::LoadWorld;
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!survivalReady_);
    if (ImGui::Button("New survival world", bw)) {
      page_ = Page::New;
      newInfo_ = {};
      spoilageChosen_ = false;
      std::snprintf(nameBuf_, sizeof nameBuf_, "World %zu", worlds_.size() + 1);
      seedBuf_[0] = 0;
    }
    if (ImGui::Button("Load world", bw)) {
      refresh();
      page_ = Page::Load;
    }
    ImGui::EndDisabled();
    if (!survivalReady_) ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "Survival can't start: %s", survivalError_.c_str());
    if (ImGui::Button("Creative building", bw)) a = Action::Creative;
    if (ImGui::Button("Settings", bw)) showSettings_ = true;
    if (ImGui::Button("Quit", bw)) a = Action::Quit;
    if (!error_.empty()) {
      ImGui::Separator();
      ImGui::PushTextWrapPos(320 * s);
      ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s", error_.c_str());
      ImGui::PopTextWrapPos();
    }
    ImGui::End();
  } else if (page_ == Page::New) {
    drawNewWorld(a);
  } else {
    drawLoadWorld(a);
  }
  if (showSettings_ || settingsChanged_) {
    std::string err;
    if (!drawSettingsWindow(settings_, &showSettings_, settingsChanged_, updater_, settingsFile_, err))
      error_ = "Can't save settings: " + err;
  }
  if (WindowShouldClose()) a = Action::Quit;
  return a;
}

void MainMenu::drawNewWorld(Action& a) {
  const float s = settings_.uiScale;
  ImGui::SetNextWindowSize(ImVec2(460 * s, 0));
  ImGui::Begin("New survival world", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
  survival::WorldInfo& in = newInfo_;
  ImGui::PushItemWidth(240 * s);
  ImGui::InputText("Name", nameBuf_, sizeof nameBuf_);
  ImGui::InputTextWithHint("Seed", "random", seedBuf_, sizeof seedBuf_);
  ImGui::SetItemTooltip("A number or a word. The same seed always makes the same world.");
  int diff = int(in.difficulty);
  const char* diffs[] = {"Relaxed", "Normal", "Demanding"};
  ImGui::Combo("Difficulty", &diff, diffs, 3);
  in.difficulty = survival::Difficulty(diff);
  ImGui::TextDisabled(diff == 0 ? "Hunger and thirst come slowly; animals bite softly. Keep everything when you die."
                      : diff == 1 ? "The intended pace. Keep everything when you die."
                                  : "Needs bite hard, tools wear fast. Twice the enemies, and tougher animals.\n"
                                    "Lose what you carry when you die.");
  // Spoilage follows the difficulty until it's chosen.
  if (!spoilageChosen_) in.spoilage = survival::defaultSpoilage(in.difficulty);
  int spoil = int(in.spoilage);
  const char* spoils[] = {"Off", "Slow", "Normal", "Fast"};
  if (ImGui::Combo("Food spoilage", &spoil, spoils, 4)) spoilageChosen_ = true;
  in.spoilage = survival::Spoilage(spoil);
  ImGui::SetItemTooltip("How fast food goes off. Keep it cool to keep it longer: a cellar, or winter.\n"
                        "Off: food never spoils.");
  if (ImGui::CollapsingHeader("World")) {
    ImGui::TextDisabled("Continents, seas and rivers 100,000 km across, made as you go: no two seeds are alike.");
    ImGui::SliderFloat("Land", &in.gen.landAmount, 0.1f, 0.9f, in.gen.landAmount < 0.35f ? "Islands" : in.gen.landAmount > 0.65f ? "Continents" : "Mixed");
    ImGui::SliderFloat("Hills", &in.gen.hills, 0.0f, 2.0f, in.gen.hills < 0.05f ? "Flat" : "%.1fx");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Hills, highlands, mesas and karst, shaped from real places: Tuscany, the Palouse, the Lake\n"
                        "District, the Smokies, Monument Valley, Guilin and more, scaled down to brick size.");
    ImGui::SliderFloat("Mountains", &in.gen.mountains, 0.3f, 2.0f, "%.1fx");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Mountain ranges, shaped from the Alps, the Dolomites, the Rockies and New Zealand's Southern Alps.");
    ImGui::SliderFloat("Trees and plants", &in.gen.vegetation, 0.3f, 2.0f, "%.1fx");
    ImGui::SliderFloat("Stone and ore", &in.gen.resourceAbundance, 0.3f, 2.0f, "%.1fx");
    ImGui::SliderFloat("Day length", &in.dayMinutes, 10, 60, "%.0f minutes");
    {
      static const char* const kSeasonNames[3] = {"6 days", "12 days", "24 days"};
      int season = 1;
      for (int i = 0; i < 3; ++i)
        if (survival::kSeasonLengths[i] == in.seasonDays) season = i;
      ImGui::Combo("Season length", &season, kSeasonNames, 3);
      in.seasonDays = survival::kSeasonLengths[season];
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Days in each season. A year is spring, summer, autumn and winter: summer days are long,\n"
                          "winter nights are long, and the stars overhead change with the seasons.");
    }
  }
  ImGui::PopItemWidth();
  ImGui::Separator();
  if (ImGui::Button("Create", ImVec2(140 * s, 36 * s))) {
    std::string name = nameBuf_;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty()) name = "My world";
    in.name = name;
    in.gen.seed = seedFromText(seedBuf_);
    const std::time_t now = std::time(nullptr);
    char d[32];
    std::strftime(d, sizeof d, "%Y-%m-%d", std::localtime(&now));
    in.created = d;
    chosenDir_ = folderFor(worldsDir_, name);
    a = Action::NewWorld;
    page_ = Page::Main;
  }
  ImGui::SameLine();
  if (ImGui::Button("Back", ImVec2(140 * s, 36 * s))) page_ = Page::Main;
  ImGui::End();
}

void MainMenu::drawLoadWorld(Action& a) {
  const float s = settings_.uiScale;
  ImGui::SetNextWindowSize(ImVec2(560 * s, 420 * s));
  ImGui::Begin("Load world", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
  ImGui::BeginChild("list", ImVec2(0, -44 * s), ImGuiChildFlags_Borders);
  if (worlds_.empty()) ImGui::TextDisabled("No worlds yet.");
  for (int i = 0; i < int(worlds_.size()); ++i) {
    const Entry& w = worlds_[std::size_t(i)];
    ImGui::PushID(i);
    const survival::Calendar cal = survival::calendarAt(w.time, w.info.dayMinutes * 60.0, w.info.seasonDays);
    char size[24] = "infinite";
    if (w.info.gen.generatorVersion < 3) std::snprintf(size, sizeof size, "%d km", w.info.gen.sizeKm);
    char line[256];
    std::snprintf(line, sizeof line, "%s\n  Day %d of %s, year %d, %s, %s, seed %llu   %s", w.info.name.c_str(),
                  cal.dayOfSeason, survival::seasonName(cal.season), cal.year,
                  survival::difficultyName(w.info.difficulty), size, (unsigned long long)w.info.gen.seed,
                  w.modified.c_str());
    if (ImGui::Selectable(line, false, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap,
                          ImVec2(0, ImGui::GetTextLineHeight() * 2.2f)) &&
        ImGui::IsMouseDoubleClicked(0)) {
      chosenDir_ = w.dir;
      a = Action::LoadWorld;
    }
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 120 * s);
    if (ImGui::Button("Play")) {
      chosenDir_ = w.dir;
      a = Action::LoadWorld;
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) confirmDelete_ = i;
    ImGui::PopID();
  }
  ImGui::EndChild();
  if (ImGui::Button("Back", ImVec2(140 * s, 36 * s))) page_ = Page::Main;
  ImGui::SameLine();
  if (ImGui::Button("Open the worlds folder", ImVec2(200 * s, 36 * s))) OpenURL(worldsDir_.c_str());
  ImGui::End();
  if (a == Action::LoadWorld) page_ = Page::Main;

  if (confirmDelete_ >= 0) ImGui::OpenPopup("Delete world?");
  if (ImGui::BeginPopupModal("Delete world?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    if (confirmDelete_ >= 0 && confirmDelete_ < int(worlds_.size())) {
      ImGui::Text("Delete \"%s\" for good? This can't be undone.", worlds_[std::size_t(confirmDelete_)].info.name.c_str());
      if (ImGui::Button("Delete", ImVec2(120 * s, 0))) {
        std::error_code ec;
        fs::remove_all(u8path(worlds_[std::size_t(confirmDelete_)].dir), ec);
        if (ec) error_ = "Couldn't delete the world: " + ec.message();
        confirmDelete_ = -1;
        refresh();
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
    }
    if (ImGui::Button("Keep it", ImVec2(120 * s, 0))) {
      confirmDelete_ = -1;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

}  // namespace pb
