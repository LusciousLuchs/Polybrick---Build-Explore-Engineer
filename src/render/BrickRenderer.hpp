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
  void begin(const foundry::compat::Camera3D& cam, const ViewSettings& view);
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
      locAmbSky_ = -1, locAmbGround_ = -1, locFog_ = -1, locFogParam_ = -1, locNLamps_ = -1;
  foundry::compat::Vector3 camPos_{};
  ViewSettings view_;
  std::size_t drawCalls_ = 0, triangles_ = 0;
  bool ready_ = false;
};

}  // namespace pb
