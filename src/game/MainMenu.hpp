// The title screen: continue, start a new survival world, load one, play creative, settings, quit.
#pragma once

#include <string>
#include <vector>

#include "app/Settings.hpp"
#include "app/Updater.hpp"
#include "survival/SurvivalWorld.hpp"

namespace pb {

class MainMenu {
 public:
  enum class Action { None, NewWorld, LoadWorld, Creative, Quit };

  MainMenu(Settings& settings, Updater& updater, std::string worldsDir, std::string settingsFile, bool survivalReady,
           std::string survivalError);

  // Call between rlImGuiBegin and rlImGuiEnd. Returns what the player chose this frame.
  Action draw();
  void refresh();  // re-reads the worlds folder
  void openSettings() { showSettings_ = true; }

  // For NewWorld: the settings chosen and the (new, empty) folder. For LoadWorld: the folder.
  const survival::WorldInfo& newWorld() const { return newInfo_; }
  const std::string& worldDir() const { return chosenDir_; }
  void setError(std::string e) { error_ = std::move(e); }

  // A folder name for a world called `name` that isn't taken yet.
  static std::string folderFor(const std::string& worldsDir, const std::string& name);

 private:
  struct Entry {
    std::string dir, folder;
    survival::WorldInfo info;
    double time = 0;
    std::string modified;
  };
  void drawBackground();
  void drawNewWorld(Action& a);
  void drawLoadWorld(Action& a);
  void drawUpdate(Action& a);  // inside the main page's panel

  Settings& settings_;
  Updater& updater_;
  std::string worldsDir_, settingsFile_;
  bool survivalReady_;
  std::string survivalError_;
  std::vector<Entry> worlds_;
  enum class Page { Main, New, Load } page_ = Page::Main;
  survival::WorldInfo newInfo_;
  bool spoilageChosen_ = false;   // the player picked a Food spoilage setting (otherwise it follows the difficulty)
  char nameBuf_[64] = "My world";
  char seedBuf_[24] = "";
  std::string chosenDir_, error_;
  int confirmDelete_ = -1;
  bool showSettings_ = false, settingsChanged_ = false;
  float time_ = 0;
};

}  // namespace pb
