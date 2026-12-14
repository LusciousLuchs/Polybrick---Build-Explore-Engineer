#include "app/Settings.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "core/util/Json.hpp"
#include "core/util/Utf8Path.hpp"

namespace pb {

void clampSettings(Settings& s) {
  s.orbitSpeed = std::clamp(s.orbitSpeed, 0.1f, 5.0f);
  s.panSpeed = std::clamp(s.panSpeed, 0.1f, 5.0f);
  s.zoomSpeed = std::clamp(s.zoomSpeed, 0.1f, 5.0f);
  s.windowWidth = std::clamp(s.windowWidth, 800, 7680);
  s.windowHeight = std::clamp(s.windowHeight, 600, 4320);
  s.fpsLimit = s.fpsLimit <= 0 ? 0 : std::clamp(s.fpsLimit, 30, 500);
  s.fov = std::clamp(s.fov, 30.0f, 100.0f);
  s.detailDistance = std::clamp(s.detailDistance, 5.0f, 200.0f);
  s.viewDistance = std::clamp(s.viewDistance, 50.0f, 2000.0f);
  s.uiScale = std::clamp(s.uiScale, 0.75f, 2.5f);
  s.mouseSensitivity = std::clamp(s.mouseSensitivity, 0.1f, 5.0f);
  s.terrainDistance = std::clamp(s.terrainDistance, 64.0f, 480.0f);
  s.renderScale = std::clamp(s.renderScale, 0.5f, 1.0f);
  s.autosaveMinutes = std::clamp(s.autosaveMinutes, 0, 60);
  {
    bool known = false;
    for (const char* api : {"auto", "vulkan", "d3d12", "d3d11", "opengl"}) known |= s.graphicsApi == api;
    if (!known) s.graphicsApi = "auto";
  }
  if (s.bloodEffects != "off" && s.bloodEffects != "stylized" && s.bloodEffects != "full") s.bloodEffects = "stylized";
  if (s.playerName.empty()) s.playerName = "Player";
  if (s.playerName.size() > 32) s.playerName.resize(32);
}

bool loadSettings(const std::string& path, Settings& out, std::string& error) {
  out = Settings{};
  std::error_code ec;
  if (!std::filesystem::exists(u8path(path), ec)) return true;
  json::Document doc;
  if (!doc.loadFile(path, error)) return false;
  json::Value r = doc.root();
  auto f = [&](const char* k, float& v) { v = float(r.number(k, v)); };
  auto i = [&](const char* k, int& v) { v = int(r.integer(k, v)); };
  auto b = [&](const char* k, bool& v) { v = r.get(k).asBool(v); };
  auto s = [&](const char* k, std::string& v) { v = r.str(k, v); };
  f("orbitSpeed", out.orbitSpeed);
  f("panSpeed", out.panSpeed);
  f("zoomSpeed", out.zoomSpeed);
  b("invertY", out.invertY);
  f("mouseSensitivity", out.mouseSensitivity);
  f("terrainDistance", out.terrainDistance);
  f("renderScale", out.renderScale);
  s("lastWorld", out.lastWorld);
  i("windowWidth", out.windowWidth);
  i("windowHeight", out.windowHeight);
  b("fullscreen", out.fullscreen);
  b("vsync", out.vsync);
  s("graphicsApi", out.graphicsApi);
  i("fpsLimit", out.fpsLimit);
  f("fov", out.fov);
  f("detailDistance", out.detailDistance);
  f("viewDistance", out.viewDistance);
  f("uiScale", out.uiScale);
  i("autosaveMinutes", out.autosaveMinutes);
  b("showStudGrid", out.showStudGrid);
  b("checkForUpdates", out.checkForUpdates);
  s("bloodEffects", out.bloodEffects);
  s("playerName", out.playerName);
  clampSettings(out);
  return true;
}

bool saveSettings(const std::string& path, const Settings& s, std::string& error) {
  json::Writer w;
  w.beginObject();
  auto kv = [&](const char* k, auto v) { w.newline().key(k).value(v); };
  kv("orbitSpeed", double(s.orbitSpeed));
  kv("panSpeed", double(s.panSpeed));
  kv("zoomSpeed", double(s.zoomSpeed));
  kv("invertY", s.invertY);
  kv("mouseSensitivity", double(s.mouseSensitivity));
  kv("terrainDistance", double(s.terrainDistance));
  kv("renderScale", double(s.renderScale));
  kv("lastWorld", std::string_view(s.lastWorld));
  kv("windowWidth", s.windowWidth);
  kv("windowHeight", s.windowHeight);
  kv("fullscreen", s.fullscreen);
  kv("vsync", s.vsync);
  kv("graphicsApi", std::string_view(s.graphicsApi));
  kv("fpsLimit", s.fpsLimit);
  kv("fov", double(s.fov));
  kv("detailDistance", double(s.detailDistance));
  kv("viewDistance", double(s.viewDistance));
  kv("uiScale", double(s.uiScale));
  kv("autosaveMinutes", s.autosaveMinutes);
  kv("showStudGrid", s.showStudGrid);
  kv("checkForUpdates", s.checkForUpdates);
  kv("bloodEffects", std::string_view(s.bloodEffects));
  kv("playerName", std::string_view(s.playerName));
  w.newline().endObject();

  std::error_code ec;
  std::filesystem::path p = u8path(path);
  if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
  std::string tmp = path + ".tmp";
  {
    std::ofstream o(u8path(tmp), std::ios::binary);
    if (!o) { error = "can't write " + tmp; return false; }
    o << w.text() << "\n";
    if (!o) { error = "can't write " + tmp; return false; }
  }
  std::filesystem::rename(u8path(tmp), u8path(path), ec);
  if (ec) { error = "can't replace " + path + ": " + ec.message(); return false; }
  return true;
}

int qualityOf(const Settings& s) {
  for (int i = 0; i < kQualityCount; ++i) {
    const QualityPreset& p = kQualityPresets[i];
    if (std::abs(s.terrainDistance - p.terrainDistance) < 0.5f && std::abs(s.detailDistance - p.detailDistance) < 0.5f &&
        std::abs(s.renderScale - p.renderScale) < 0.005f)
      return i;
  }
  return -1;
}

bool applyQuality(Settings& s, const char* id) {
  for (const QualityPreset& p : kQualityPresets)
    if (std::string(id) == p.id) {
      s.terrainDistance = p.terrainDistance;
      s.detailDistance = p.detailDistance;
      s.renderScale = p.renderScale;
      return true;
    }
  return false;
}

}  // namespace pb
