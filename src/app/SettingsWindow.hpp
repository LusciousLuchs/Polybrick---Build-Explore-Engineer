// The Settings window, shared by the main menu, the creative editor and survival.
#pragma once

#include <initializer_list>
#include <string>

#include "app/Settings.hpp"
#include "app/Updater.hpp"

namespace pb {

// Draws the window while *open. `changed` remembers unsaved edits between frames; the file is saved when the window
// closes. Returns false (with `error`) if saving failed.
bool drawSettingsWindow(Settings& s, bool* open, bool& changed, const Updater& updater, const std::string& file,
                        std::string& error);

// The page shown next time the window opens (or now, if it's open).
enum class SettingsPage { Gameplay, Controls, Display, Graphics, Interface, System };
void showSettingsPage(SettingsPage p);
void setControlsSearch(const char* text);  // what the Controls page's search box holds

// The Controls help window (F1): the keys bound to the actions of these groups that `show` accepts, as they are now.
// Returns true when its "Change keys" button was pressed (the caller opens Settings; the Controls page is selected).
bool drawControlsHelp(const Settings& s, bool* open, std::initializer_list<ActionGroup> groups, bool (*show)(Act),
                      const char* footer);

// The frame rate in the top right corner, if Settings > Interface > Show frame rate is on. Call inside an ImGui frame.
void drawFpsCorner(const Settings& s, float top = 8);

}  // namespace pb
