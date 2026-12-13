// Player settings: kept in settings.json in the user's app data folder (see Paths.hpp). Unknown or missing keys
// fall back to the defaults below, so an old settings file keeps working after an update.
#pragma once

#include <string>

namespace pb {

struct Settings {
  // Controls
  float orbitSpeed = 1.0f;       // camera turn speed with the right mouse button
  float panSpeed = 1.0f;         // middle mouse button and WASD
  float zoomSpeed = 1.0f;        // mouse wheel
  bool invertY = false;          // invert vertical camera turning
  float mouseSensitivity = 1.0f; // looking around in survival (first person)

  // Display
  int windowWidth = 1600;
  int windowHeight = 900;
  bool fullscreen = false;
  bool vsync = true;
  // Graphics API, used from the next start: "auto" (Vulkan, then Direct3D 12, Direct3D 11, OpenGL), "vulkan", "d3d12",
  // "d3d11" or "opengl". If the chosen one can't start, the others are tried.
  std::string graphicsApi = "auto";
  int fpsLimit = 144;            // 0 = no limit
  float fov = 50.0f;             // degrees, vertical
  float detailDistance = 25.0f;  // metres: parts nearer than this use their detailed model
  float viewDistance = 400.0f;   // metres: fog reaches full strength here
  float uiScale = 1.0f;

  float terrainDistance = 200.0f; // metres: how far survival terrain is drawn

  // Survival
  std::string lastWorld;         // folder name of the world "Continue" opens

  // Building
  int autosaveMinutes = 2;       // 0 = off
  bool showStudGrid = true;      // the studded ground

  // Updates
  bool checkForUpdates = true;   // ask GitHub for a newer release at start-up

  // Combat (Phase 6; stored now so the choice survives until then). One of "off", "stylized", "full".
  std::string bloodEffects = "stylized";

  // Multiplayer (later phases)
  std::string playerName = "Player";
};

// Missing file: the defaults, and true. A damaged file: the defaults, false and a reason.
bool loadSettings(const std::string& path, Settings& out, std::string& error);
bool saveSettings(const std::string& path, const Settings& s, std::string& error);

// Keeps every value in its allowed range (a hand-edited file can hold anything).
void clampSettings(Settings& s);

}  // namespace pb
