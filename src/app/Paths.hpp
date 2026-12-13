// Where things live on disk.
//   Game root:   the folder holding data/ (next to the exe, or a parent of it when running from a build folder).
//   User folder: %APPDATA%\PolyBrick on Windows (settings, logs, update downloads).
//   Blueprints:  Documents\PolyBrick\Blueprints, where players can find and share their builds.
#pragma once

#include <string>

namespace pb::paths {

std::string exePath();
// Looks for data/parts in the exe's folder and up to four parents, then in the working folder.
std::string findGameRoot(const std::string& override = {});
std::string userDir();
std::string blueprintDir();
// Creates the folder (and its parents) if needed.
bool ensureDir(const std::string& dir);

}  // namespace pb::paths
