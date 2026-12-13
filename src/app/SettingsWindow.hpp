// The Settings window, shared by the main menu, the creative editor and survival.
#pragma once

#include <string>

#include "app/Settings.hpp"
#include "app/Updater.hpp"

namespace pb {

// Draws the window while *open. `changed` remembers unsaved edits between frames; the file is saved when the window
// closes. Returns false (with `error`) if saving failed.
bool drawSettingsWindow(Settings& s, bool* open, bool& changed, const Updater& updater, const std::string& file,
                        std::string& error);

}  // namespace pb
