// The build mode editor: an orbit camera over the studded ground, a part browser and colour palette, placing parts
// with snapping, selecting, moving, copying, painting and deleting, undo and redo, saving and opening blueprints.
//
// Every change goes through a command sent to the local server (net::LocalSession), exactly as it will in
// multiplayer; the scene the editor shows is the client's replica.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "app/Settings.hpp"
#include "app/Updater.hpp"
#include "compat/raylib.hpp"
#include "core/command/Commands.hpp"
#include "editor/Placer.hpp"
#include "net/Session.hpp"
#include "render/BrickRenderer.hpp"

namespace pb {

struct EditorPaths {
  std::string gameRoot, userDir, blueprintDir, settingsFile;
};

class Editor {
 public:
  Editor(const PartLibrary& lib, BrickRenderer& renderer, Settings& settings, Updater& updater, EditorPaths paths);

  void update(float dt);
  void draw();
  bool quitRequested() const { return quit_; }
  bool exitToMenu() const { return exitToMenu_; }
  void shutdown();  // autosaves and saves settings

  // ---- Start-up and test hooks ----
  bool loadBlueprint(const std::string& path, bool undoable);
  void buildWelcomeModel();
  void holdNewPart(PartIndex def);
  void setCursorOverride(foundry::compat::Vector2 p) { cursorOverride_ = p; hasCursorOverride_ = true; }
  void setCamera(float yaw, float pitch, float dist, foundry::compat::Vector3 target);
  bool clickPlace();  // places the held parts where the ghost is, as a click would
  void selectAll();
  const Scene& scene() const { return session_->client().scene(); }
  const std::string& status() const { return status_; }

 private:
  // Edits
  bool run(Command cmd, const char* what);
  bool run(std::vector<Command> cmds, const char* what);
  void undo();
  void redo();
  void deleteSelection();
  void copySelection();
  void paste();
  void grabSelection();
  void paintSelection(ColorIndex c);
  void dropHeld();
  void eyedropper();
  void newScene();
  bool saveTo(const std::string& path, bool quiet);
  void autosave();
  void screenshot();

  // Input and camera
  foundry::compat::Vector2 cursor() const;
  foundry::compat::Camera3D camera() const;
  void updateCamera(float dt, bool mouseFree, bool keysFree);
  void updateHover();
  void focusOn(const std::vector<PartId>& ids);

  // UI
  void drawMenu();
  void drawPartBrowser();
  void drawPalette();
  void drawStatusBar();
  void drawHelp();
  void drawSettings();
  void drawFileDialog();
  void drawUpdateNotice();
  void drawAbout();
  void drawHud();
  void setStatus(std::string s);
  std::vector<std::string> listBlueprints() const;

  const PartLibrary& lib_;
  BrickRenderer& r_;
  Settings& settings_;
  Updater& updater_;
  EditorPaths paths_;
  std::unique_ptr<net::LocalSession> session_;
  History history_;

  // Camera
  foundry::compat::Vector3 target_{0, 0, 0};
  float yaw_ = 0.75f, pitch_ = 0.55f, dist_ = 9.0f;

  // Mouse and hover
  foundry::compat::Vector2 cursorOverride_{};
  bool hasCursorOverride_ = false;
  bool hoverValid_ = false;
  RayHit hover_;
  bool boxSelecting_ = false, pressedInView_ = false;
  foundry::compat::Vector2 pressPos_{};

  // Held parts
  HeldGroup held_;
  std::vector<PartId> moving_;      // non-empty: the held parts are these parts, being moved (sorted)
  PlacementTry ghost_;
  int leadCycle_ = 0;
  Orientation lastTurn_;           // new parts from the browser start turned like the last one
  PartIndex browserPart_ = kNoPart;
  HeldGroup clipboard_;

  // Selection (sorted)
  std::vector<PartId> selection_;

  // Paint
  ColorIndex color_ = 0;
  MaterialIndex material_ = 0;

  // Files
  std::string currentFile_;        // full path, empty if never saved
  bool dirty_ = false, autosaveDirty_ = false;
  float autosaveTimer_ = 0;

  // Windows
  bool showParts_ = true, showPalette_ = true, showHelp_ = false, showSettings_ = false, showAbout_ = false,
       showStats_ = false, settingsChanged_ = false, updateNoticeClosed_ = false;
  int fileDialog_ = 0;             // 0 none, 1 open, 2 save as
  char fileName_[128] = "";
  char search_[64] = "";
  int category_ = 0;

  std::string status_;
  float statusTime_ = 0;
  float time_ = 0;
  bool quit_ = false, exitToMenu_ = false;
};

}  // namespace pb
