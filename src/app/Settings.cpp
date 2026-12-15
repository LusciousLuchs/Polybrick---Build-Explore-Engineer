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
  s.terrainDistance = std::clamp(s.terrainDistance, 38.4f, 480.0f);
  s.renderScale = std::clamp(s.renderScale, 0.5f, 1.0f);
  s.autosaveMinutes = std::clamp(s.autosaveMinutes, 0, 60);
  s.messageSeconds = std::clamp(s.messageSeconds, 2.0f, 20.0f);
  s.crosshairSize = std::clamp(s.crosshairSize, 0.5f, 2.5f);
  s.crosshairColour = std::clamp(s.crosshairColour, 0, kCrosshairColourCount - 1);
  s.hurtFlash = std::clamp(s.hurtFlash, 0.0f, 1.0f);
  s.brightness = std::clamp(s.brightness, 0.5f, 2.0f);
  s.sunShadows = std::clamp(s.sunShadows, 0, 2);
  s.animalDistance = std::clamp(s.animalDistance, 40.0f, 250.0f);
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
  b("sprintToggle", out.sprintToggle);
  b("sneakToggle", out.sneakToggle);
  b("headBob", out.headBob);
  b("pauseWhenUnfocused", out.pauseWhenUnfocused);
  f("messageSeconds", out.messageSeconds);
  b("showAimText", out.showAimText);
  b("showAnimalNames", out.showAnimalNames);
  b("showCrosshair", out.showCrosshair);
  f("crosshairSize", out.crosshairSize);
  i("crosshairColour", out.crosshairColour);
  b("showHitMarker", out.showHitMarker);
  b("showHeldItem", out.showHeldItem);
  f("hurtFlash", out.hurtFlash);
  b("showFps", out.showFps);
  b("showPosition", out.showPosition);
  f("brightness", out.brightness);
  i("sunShadows", out.sunShadows);
  f("animalDistance", out.animalDistance);
  // Controls: {"foot.jump": ["Space", ""], ...}, only the ones changed from the defaults.
  {
    const json::Value c = r.get("controls");
    if (c.isObject()) {
      std::vector<BindingText> rows;
      for (const std::string& k : c.keys()) {
        const json::Value v = c.get(k.c_str());
        if (!v.isArray()) continue;
        rows.push_back({k, std::string(v.at(0).asString()), std::string(v.at(1).asString())});
      }
      applyBindingText(out.controls, rows);
    }
  }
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
  kv("sprintToggle", s.sprintToggle);
  kv("sneakToggle", s.sneakToggle);
  kv("headBob", s.headBob);
  kv("pauseWhenUnfocused", s.pauseWhenUnfocused);
  kv("messageSeconds", double(s.messageSeconds));
  kv("showAimText", s.showAimText);
  kv("showAnimalNames", s.showAnimalNames);
  kv("showCrosshair", s.showCrosshair);
  kv("crosshairSize", double(s.crosshairSize));
  kv("crosshairColour", s.crosshairColour);
  kv("showHitMarker", s.showHitMarker);
  kv("showHeldItem", s.showHeldItem);
  kv("hurtFlash", double(s.hurtFlash));
  kv("showFps", s.showFps);
  kv("showPosition", s.showPosition);
  kv("brightness", double(s.brightness));
  kv("sunShadows", s.sunShadows);
  kv("animalDistance", double(s.animalDistance));
  w.newline().key("controls").beginObject();
  for (const BindingText& b : changedBindings(s.controls)) {
    w.newline().key(b.id).beginArray();
    w.value(std::string_view(b.main)).value(std::string_view(b.second));
    w.endArray();
  }
  w.newline().endObject();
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
