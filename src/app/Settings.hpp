// Player settings: kept in settings.json in the user's app data folder (see Paths.hpp). Unknown or missing keys
// fall back to the defaults below, so an old settings file keeps working after an update.
#pragma once

#include <string>

#include "app/Controls.hpp"

namespace pb {

struct Settings {
  // Controls
  float orbitSpeed = 1.0f;       // camera turn speed with the right mouse button
  float panSpeed = 1.0f;         // middle mouse button and WASD
  float zoomSpeed = 1.0f;        // mouse wheel
  bool invertY = false;          // invert vertical camera turning
  float mouseSensitivity = 1.0f; // looking around in survival (first person)
  bool sprintToggle = false;     // press Sprint once to start, again to stop (instead of holding it)
  bool sneakToggle = false;      // the same for Sneak
  Bindings controls;             // keys and mouse buttons for every action (settings.json keeps only the changed ones)

  // Gameplay
  bool headBob = true;           // the view bobs as you walk
  bool pauseWhenUnfocused = true;  // survival pauses when you switch to another window
  float messageSeconds = 6.0f;   // how long messages stay on screen
  bool showAimText = true;       // the name of what you aim at, under the crosshair
  bool showAnimalNames = true;   // names over the animals you've tamed

  // Interface
  bool showCrosshair = true;
  float crosshairSize = 1.0f;    // 0.5..2.5
  int crosshairColour = 0;       // index into kCrosshairColours
  bool showHitMarker = true;     // a cross over the crosshair when a blow lands
  bool showHeldItem = true;      // what's in your hand, drawn in first person
  float hurtFlash = 1.0f;        // 0..1: how strongly the screen edge flashes red when you're hurt
  bool showFps = false;          // frame rate in the top right corner
  bool showPosition = false;     // survival: where you are and which way you face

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

  float terrainDistance = 201.6f; // metres: survival render distance (21 chunks of 9.6 m)
  float brightness = 1.0f;        // 0.5..2: survival ambient light (shadows and nights)
  int sunShadows = 2;             // shadows cast by the sun (and a bright moon): 0 off, 1 short (25 m), 2 long (50 m)
  float animalDistance = 160.0f;  // metres: animals further than this aren't drawn (they still live)
  float renderScale = 1.0f;       // 0.5..1: the 3D view is drawn at this fraction of the window's size, then stretched
                                  // (a big saving on older graphics chips; the interface stays sharp)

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

struct CrosshairColour {
  const char* name;
  unsigned char r, g, b;
};
inline constexpr CrosshairColour kCrosshairColours[] = {
    {"White", 255, 255, 255}, {"Yellow", 255, 230, 60}, {"Green", 90, 255, 120}, {"Cyan", 80, 230, 255}, {"Pink", 255, 110, 200}};
inline constexpr int kCrosshairColourCount = 5;

// Window sizes offered in Settings > Display.
inline constexpr int kWindowSizes[][2] = {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
inline constexpr int kWindowSizeCount = 6;

// Graphics quality presets: how far terrain and nature are drawn, where the detailed models start, the 3D resolution.
struct QualityPreset {
  const char* id;    // "low"
  const char* name;  // "Low"
  float terrainDistance, detailDistance, renderScale;
};
inline constexpr QualityPreset kQualityPresets[] = {{"low", "Low", 120, 12, 0.67f},
                                                    {"medium", "Medium", 160, 18, 0.85f},
                                                    {"high", "High", 200, 25, 1.0f},
                                                    {"ultra", "Ultra", 320, 40, 1.0f}};
inline constexpr int kQualityCount = 4;
// The preset the settings match, or -1 (custom).
int qualityOf(const Settings& s);
// Applies a preset by id; false if there's no such preset.
bool applyQuality(Settings& s, const char* id);

}  // namespace pb
