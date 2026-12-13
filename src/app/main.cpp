// PolyBrick: the game's entry point. Finds the game files, loads settings and the part library, opens the window and
// runs the build mode editor.
//
// Options (mostly for testing):
//   --root DIR          use this game folder (the one holding data/) instead of looking next to the exe
//   --load FILE         open this blueprint instead of the last autosave
//   --fresh             start with the welcome model: no autosave, no update check, settings not saved
//   --frames N          quit after N frames            --shot FILE   save a screenshot of the last frame (.png)
//   --size WxH          window size for this run       --hold PART   start holding a part (e.g. pb:brick_2x4)
//   --cursor X,Y        pretend the mouse is here      --click N     click (place) on frame N
//   --camera YAW,PITCH,DIST,X,Y,Z   point the camera   --check-update   check for updates even with --fresh
//   --update-self-test  check for an update and download it (without installing), print what happened, and quit
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <chrono>
#include <thread>

#include "app/Paths.hpp"
#include "app/Settings.hpp"
#include "app/Updater.hpp"
#include "compat/raylib.hpp"
#include "core/util/Utf8Path.hpp"
#include "editor/Editor.hpp"
#include "render/BrickRenderer.hpp"
#include "ui/rlImGui.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#ifndef PB_VERSION
#define PB_VERSION "0.0.0-dev"
#endif

using namespace foundry::compat;

namespace {

FILE* g_log = nullptr;

void logLine(const std::string& s) {
  if (!g_log) return;
  std::fprintf(g_log, "%s\n", s.c_str());
  std::fflush(g_log);
}

void fatal(const std::string& msg) {
  logLine("error: " + msg);
#ifdef _WIN32
  MessageBoxA(nullptr, msg.c_str(), "PolyBrick", MB_OK | MB_ICONERROR);
#else
  std::fprintf(stderr, "%s\n", msg.c_str());
#endif
}

}  // namespace

int main(int argc, char** argv) {
  std::string rootArg, load, shot, hold;
  int frames = -1, clickFrame = -1, width = 0, height = 0;
  bool fresh = false, forceCheck = false, hasCursor = false, hasCam = false;
  float cx = 0, cy = 0, cam[6] = {0, 0, 0, 0, 0, 0};
  for (int i = 1; i < argc; ++i) {
    auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
    if (!std::strcmp(argv[i], "--root")) rootArg = next();
    else if (!std::strcmp(argv[i], "--load")) load = next();
    else if (!std::strcmp(argv[i], "--fresh")) fresh = true;
    else if (!std::strcmp(argv[i], "--frames")) frames = std::atoi(next());
    else if (!std::strcmp(argv[i], "--shot")) shot = next();
    else if (!std::strcmp(argv[i], "--hold")) hold = next();
    else if (!std::strcmp(argv[i], "--click")) clickFrame = std::atoi(next());
    else if (!std::strcmp(argv[i], "--check-update")) forceCheck = true;
    else if (!std::strcmp(argv[i], "--size")) std::sscanf(next(), "%dx%d", &width, &height);
    else if (!std::strcmp(argv[i], "--cursor")) hasCursor = std::sscanf(next(), "%f,%f", &cx, &cy) == 2;
    else if (!std::strcmp(argv[i], "--camera"))
      hasCam = std::sscanf(next(), "%f,%f,%f,%f,%f,%f", &cam[0], &cam[1], &cam[2], &cam[3], &cam[4], &cam[5]) == 6;
  }

  for (int i = 1; i < argc; ++i)
    if (!std::strcmp(argv[i], "--update-self-test")) {
      pb::Updater u(PB_VERSION, pb::paths::userDir());
      auto wait = [&] {
        while (u.state() == pb::Updater::State::Checking || u.state() == pb::Updater::State::Downloading)
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
      };
      u.checkAsync();
      wait();
      std::printf("check: %s\n", u.message().c_str());
      if (u.state() == pb::Updater::State::Available) {
        u.downloadAsync();
        wait();
        std::printf("download: %s\n", u.message().c_str());
      }
      const auto st = u.state();
      return (st == pb::Updater::State::UpToDate || st == pb::Updater::State::Ready) ? 0 : 1;
    }

  pb::EditorPaths paths;
  paths.gameRoot = pb::paths::findGameRoot(rootArg);
  paths.userDir = pb::paths::userDir();
  paths.blueprintDir = pb::paths::blueprintDir();
  paths.settingsFile = pb::u8string(pb::u8path(paths.userDir) / "settings.json");
  pb::paths::ensureDir(paths.userDir);
  if (!fresh) g_log = std::fopen(pb::u8string(pb::u8path(paths.userDir) / "polybrick.log").c_str(), "w");
  {
    const std::time_t now = std::time(nullptr);
    char when[64];
    std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    logLine(std::string("PolyBrick ") + PB_VERSION + ", started " + when);
  }
  if (paths.gameRoot.empty()) {
    fatal("PolyBrick can't find its game files (the data folder). Please reinstall the game.");
    return 1;
  }
  logLine("game folder: " + paths.gameRoot);

  pb::Settings settings;
  std::string err;
  if (!fresh && !pb::loadSettings(paths.settingsFile, settings, err))
    logLine("settings file damaged, using defaults: " + err);
  if (width > 0 && height > 0) {
    settings.windowWidth = width;
    settings.windowHeight = height;
    settings.fullscreen = false;
  }

  pb::PartLibrary lib;
  err.clear();
  if (!lib.loadPack(pb::u8string(pb::u8path(paths.gameRoot) / "data"), err)) {
    fatal("The game's part data is damaged. Please reinstall the game.\n\n" + err.substr(0, 1500));
    return 1;
  }
  logLine("parts: " + std::to_string(lib.partCount()));

  unsigned flags = FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT;
  if (settings.vsync) flags |= FLAG_VSYNC_HINT;
  SetConfigFlags(flags);
  InitWindow(settings.windowWidth, settings.windowHeight, "PolyBrick");
  if (!IsWindowReady()) {
    fatal("PolyBrick couldn't open its window. It needs a graphics card with Vulkan 1.3 and up-to-date drivers.");
    return 1;
  }
  SetExitKey(0);
  SetWindowMinSize(800, 600);
  SetTargetFPS(settings.fpsLimit);
  if (settings.fullscreen) ToggleFullscreen();
  rlImGuiSetup(true);

  pb::BrickRenderer renderer;
  err.clear();
  if (!renderer.init(lib, paths.gameRoot, err)) {
    fatal("PolyBrick couldn't start its renderer.\n\n" + err);
    CloseWindow();
    return 1;
  }
  if (!err.empty()) logLine("missing meshes (drawn as boxes):\n" + err);

  pb::Updater updater(PB_VERSION, paths.userDir);
  if ((settings.checkForUpdates && !fresh) || forceCheck) updater.checkAsync();

  pb::Editor editor(lib, renderer, settings, updater, paths);
  const std::string autosavePath = pb::u8string(pb::u8path(paths.blueprintDir) / "autosave.pbb");
  std::error_code ec;
  if (!load.empty()) editor.loadBlueprint(load, false);
  else if (!fresh && std::filesystem::exists(pb::u8path(autosavePath), ec) && editor.loadBlueprint(autosavePath, false)) {
  } else editor.buildWelcomeModel();
  if (hasCam) editor.setCamera(cam[0], cam[1], cam[2], {cam[3], cam[4], cam[5]});
  if (hasCursor) editor.setCursorOverride({cx, cy});
  if (!hold.empty()) editor.holdNewPart(lib.findPart(hold));

  int frame = 0;
  while (!editor.quitRequested() && (frames < 0 || frame < frames)) {
    const float dt = frames > 0 ? 1.0f / 60.0f : std::min(GetFrameTime(), 0.1f);
    editor.update(dt);
    if (frame == clickFrame) editor.clickPlace();
    if (!shot.empty() && frame == frames - 1) TakeScreenshot(shot.c_str());
    BeginDrawing();
    editor.draw();
    EndDrawing();
    ++frame;
  }
  if (!fresh) editor.shutdown();
  logLine("status: " + editor.status());
  logLine("parts at exit: " + std::to_string(editor.scene().partCount()));
  renderer.shutdown();
  rlImGuiShutdown();
  CloseWindow();
  if (g_log) std::fclose(g_log);
  std::printf("ok: %d frames, %zu parts\n", frame, editor.scene().partCount());
  return 0;
}
