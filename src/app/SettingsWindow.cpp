#include "app/SettingsWindow.hpp"

#include <cmath>
#include <cstdio>

#include "compat/raylib.hpp"
#include "imgui.h"

using namespace foundry::compat;

namespace pb {

bool drawSettingsWindow(Settings& s, bool* open, bool& changed, const Updater& updater, const std::string& file,
                        std::string& error) {
  if (*open) {
    ImGui::SetNextWindowSize(ImVec2(460 * s.uiScale, 0), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::Begin("Settings", open, ImGuiWindowFlags_AlwaysAutoResize)) {
      bool ch = false;
      if (ImGui::CollapsingHeader("Controls", ImGuiTreeNodeFlags_DefaultOpen)) {
        ch |= ImGui::SliderFloat("Mouse look speed", &s.mouseSensitivity, 0.1f, 5.0f, "%.1f");
        ch |= ImGui::Checkbox("Invert up/down", &s.invertY);
        ImGui::TextDisabled("Building camera");
        ch |= ImGui::SliderFloat("Turn speed", &s.orbitSpeed, 0.1f, 5.0f, "%.1f");
        ch |= ImGui::SliderFloat("Slide speed", &s.panSpeed, 0.1f, 5.0f, "%.1f");
        ch |= ImGui::SliderFloat("Zoom speed", &s.zoomSpeed, 0.1f, 5.0f, "%.1f");
      }
      if (ImGui::CollapsingHeader("Display", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::Checkbox("Full screen", &s.fullscreen)) {
          ch = true;
          if (s.fullscreen != IsWindowFullscreen()) ToggleFullscreen();
        }
        ch |= ImGui::SliderFloat("Field of view", &s.fov, 30.0f, 100.0f, "%.0f deg");
        if (ImGui::SliderInt("Frame limit", &s.fpsLimit, 0, 500, s.fpsLimit == 0 ? "No limit" : "%d fps")) {
          ch = true;
          SetTargetFPS(s.fpsLimit);
        }
        ch |= ImGui::Checkbox("V-sync (after restart)", &s.vsync);
        {
          const char* ids[] = {"auto", "vulkan", "d3d12", "d3d11", "opengl"};
          const char* labels[] = {"Automatic", "Vulkan", "Direct3D 12", "Direct3D 11", "OpenGL"};
          int cur = 0;
          for (int i = 0; i < 5; ++i)
            if (s.graphicsApi == ids[i]) cur = i;
          if (ImGui::Combo("Graphics API (after restart)", &cur, labels, 5)) {
            s.graphicsApi = ids[cur];
            ch = true;
          }
          ImGui::TextDisabled("Running on %s, %s", GetGraphicsApiName(), GetGraphicsDeviceName());
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Automatic tries Vulkan, then Direct3D 12, Direct3D 11 and OpenGL.\n"
                              "Pick another one if the game looks wrong or runs slowly on your PC.");
        }
        {
          int cur = qualityOf(s);
          if (cur < 0) cur = kQualityCount;  // Custom
          const char* labels[kQualityCount + 1];
          for (int i = 0; i < kQualityCount; ++i) labels[i] = kQualityPresets[i].name;
          labels[kQualityCount] = "Custom";
          if (ImGui::Combo("Graphics quality", &cur, labels, kQualityCount + 1) && cur < kQualityCount) {
            applyQuality(s, kQualityPresets[cur].id);
            ch = true;
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Low suits older laptops and integrated graphics; Ultra, a recent graphics card.\n"
                              "The sliders below fine-tune it.");
        }
        {
          int pct = int(std::lround(s.renderScale * 100));
          if (ImGui::SliderInt("3D resolution", &pct, 50, 100, "%d%%")) {
            s.renderScale = float(pct) / 100.0f;
            ch = true;
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Draws the world at a lower resolution and stretches it to the window.\n"
                              "The biggest saving on a slow graphics chip; the interface stays sharp.");
        }
        ch |= ImGui::SliderFloat("Terrain distance", &s.terrainDistance, 64.0f, 480.0f, "%.0f m");
        ch |= ImGui::SliderFloat("Detail distance", &s.detailDistance, 5.0f, 200.0f, "%.0f m");
        ch |= ImGui::SliderFloat("Building view distance", &s.viewDistance, 50.0f, 2000.0f, "%.0f m");
        ch |= ImGui::SliderFloat("Interface size", &s.uiScale, 0.75f, 2.5f, "%.2f");
        ch |= ImGui::Checkbox("Studded ground (building)", &s.showStudGrid);
      }
      if (ImGui::CollapsingHeader("Saving", ImGuiTreeNodeFlags_DefaultOpen))
        ch |= ImGui::SliderInt("Autosave every", &s.autosaveMinutes, 0, 30, s.autosaveMinutes == 0 ? "Off" : "%d min");
      if (ImGui::CollapsingHeader("Updates", ImGuiTreeNodeFlags_DefaultOpen)) {
        ch |= ImGui::Checkbox("Check for updates at start-up", &s.checkForUpdates);
        ImGui::TextDisabled("%s", updater.message().empty() ? "Not checked yet." : updater.message().c_str());
      }
      if (ImGui::CollapsingHeader("Combat")) {
        const char* blood[] = {"off", "stylized", "full"};
        const char* labels[] = {"Off", "Stylised", "Full"};
        int cur = 1;
        for (int i = 0; i < 3; ++i)
          if (s.bloodEffects == blood[i]) cur = i;
        if (ImGui::Combo("Blood effects", &cur, labels, 3)) {
          s.bloodEffects = blood[cur];
          ch = true;
        }
        ImGui::TextDisabled("Used once combat arrives.");
      }
      if (ImGui::CollapsingHeader("Multiplayer")) {
        char name[33];
        std::snprintf(name, sizeof name, "%s", s.playerName.c_str());
        if (ImGui::InputText("Player name", name, sizeof name)) {
          s.playerName = name;
          ch = true;
        }
      }
      ImGui::Separator();
      if (ImGui::Button("Reset to defaults")) {
        const bool fs = s.fullscreen;
        const std::string last = s.lastWorld;
        s = Settings{};
        s.lastWorld = last;
        if (fs != s.fullscreen) ToggleFullscreen();
        SetTargetFPS(s.fpsLimit);
        ch = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("Close")) *open = false;
      if (ch) {
        clampSettings(s);
        changed = true;
      }
    }
    ImGui::End();
  }
  // Save when the window closes (not on every slider step).
  if (!*open && changed) {
    changed = false;
    return saveSettings(file, s, error);
  }
  return true;
}

}  // namespace pb
