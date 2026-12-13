// Draws the construction: one GPU-resident mesh per part type (a detailed and a far version), lit by a sun, a fill
// light and sky/ground ambient, with distance fog; plus the studded ground and ghosts of parts being placed.
//
// Phase 1 uses the Gunsmith lit shader that ships precompiled in Foundry. PolyBrick gets its own shaders (with
// instancing and shadows) once Foundry can register a game's shaders (Phase 1 plan, step 1.5).
#pragma once

#include <string>
#include <vector>

#include "compat/raylib.hpp"
#include "core/assembly/Scene.hpp"

namespace pb {

// A point light: a fire, a lamp. `color` is colour times power.
struct Lamp {
  foundry::compat::Vector3 pos{}, color{1, 0.8f, 0.6f};
  float reach = 8.0f;  // metres
};

// The light of the moment: the editor uses the defaults (a bright day); survival sets the sun by time of day.
struct Lighting {
  foundry::compat::Vector3 sunDir{-0.45f, 0.82f, 0.36f}, sunCol{1.0f, 0.97f, 0.91f};
  foundry::compat::Vector3 fillDir{0.55f, 0.25f, -0.8f}, fillCol{0.75f, 0.84f, 1.0f};
  foundry::compat::Vector3 ambSky{0.74f, 0.80f, 0.90f}, ambGround{0.46f, 0.44f, 0.40f};
  foundry::compat::Color sky{186, 212, 236, 255};
  std::vector<Lamp> lamps;  // up to 16 are used
};

struct ViewSettings {
  float detailDistance = 25.0f;  // metres
  float viewDistance = 400.0f;   // metres
  bool studGrid = true;
};

class BrickRenderer {
 public:
  // Loads every part's meshes. Missing or broken meshes are listed in `errors`; those parts draw as boxes.
  bool init(const PartLibrary& lib, const std::string& gameRoot, std::string& errors);
  void shutdown();

  // Clears to the sky colour, sets the lights and starts 3D drawing.
  void begin(const foundry::compat::Camera3D& cam, const ViewSettings& view, const Lighting& light = Lighting{});
  void end();

  void drawGround(foundry::compat::Vector3 focus);
  // A part in its own colour. `tint` (0..1) mixes in `tintColor`, for selection and hover.
  void drawPart(const PartInstance& p, float alpha = 1.0f, float tint = 0.0f,
                foundry::compat::Color tintColor = {255, 255, 255, 255});
  // Everything in the scene except `hidden` (sorted ids), with `highlight` (sorted) drawn tinted.
  void drawScene(const Scene& scene, const std::vector<PartId>& hidden, const std::vector<PartId>& highlight,
                 PartId hover);
  void drawBoxOutline(const TickBox& box, foundry::compat::Color c);

  // The model matrix that puts part type `def` at `pos` (ticks) turned by `rot`, in metres.
  foundry::compat::Matrix partMatrix(PartIndex def, IVec3 pos, Orientation rot) const;
  foundry::compat::Color colorOf(ColorIndex c, MaterialIndex m) const;

  // Any GPU-resident mesh with the lit shader, optionally textured (texture x colour).
  void drawMesh(const foundry::compat::Mesh& m, foundry::compat::Matrix t, foundry::compat::Color c, float spec,
                const foundry::compat::Texture2D* tex = nullptr);
  const ViewSettings& view() const { return view_; }
  foundry::compat::Vector3 cameraPosition() const { return camPos_; }

  std::size_t drawCalls() const { return drawCalls_; }
  std::size_t triangles() const { return triangles_; }

 private:
  struct PartMesh {
    foundry::compat::Mesh near{}, far{};
    bool hasNear = false, hasFar = false;
  };
  void drawMeshAt(const foundry::compat::Mesh& m, foundry::compat::Matrix t, foundry::compat::Color c, float spec);

  const PartLibrary* lib_ = nullptr;
  std::vector<PartMesh> meshes_;
  foundry::compat::Shader lit_{};
  foundry::compat::Material mat_{}, groundMat_{};
  foundry::compat::Mesh box_{}, ground_{};
  foundry::compat::Texture2D studTex_{};
  int locView_ = -1, locSpec_ = -1, locLight_ = -1, locLightCol_ = -1, locFill_ = -1, locFillCol_ = -1,
      locAmbSky_ = -1, locAmbGround_ = -1, locFog_ = -1, locFogParam_ = -1, locNLamps_ = -1, locLampPos_ = -1,
      locLampCol_ = -1, locLampDir_ = -1;
  foundry::compat::Texture2D defaultTex_{};
  foundry::compat::Vector3 camPos_{};
  ViewSettings view_;
  std::size_t drawCalls_ = 0, triangles_ = 0;
  bool ready_ = false;
};

}  // namespace pb
