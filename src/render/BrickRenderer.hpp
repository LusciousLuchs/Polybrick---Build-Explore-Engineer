// Draws the construction: one GPU-resident mesh per part type (a detailed and a far version), lit by a sun, a fill
// light and sky/ground ambient, with distance fog; plus the studded ground and ghosts of parts being placed.
//
// Shaders (all precompiled in Foundry): the Gunsmith lit shader for single meshes in one colour; PolyBrick's own
// `litvc` for batches with a colour per vertex (a chunk's trees and rocks in one draw); and `terrain`, which tiles
// studs on top faces and plate sides elsewhere, so a terrain chunk of any materials is one draw.
//
// Culling: begin() works out the camera's view volume; callers ask inView() before drawing anything sizeable, so
// what's behind you, off to the side or past the view distance costs nothing on the GPU.
//
// Sun shadows: begin() aims Foundry's shadow map at the ground round the camera (ViewSettings::shadowRadius). Things
// drawn inside a Thing cast into it when they're near enough, even out of view (a tree behind you still shades the
// path ahead); `litvc` and `terrain` receive them.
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
  // Sun shadows reach this far round their focus (metres; 0 = none). The focus is a little ahead of the camera, or
  // with shadowAtTarget the point it looks at (the editor's orbiting view).
  float shadowRadius = 0.0f;
  bool shadowAtTarget = false;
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
  // A part in its own colour, with its layers (PartDef::layers) for `state`. `tint` (0..1) mixes in `tintColor`, for
  // selection and hover. `frame`, if given, carries the part's own lattice into the drawing space: a vessel's parts
  // are placed in its lattice (ticks from its origin), and the frame turns and moves them to where it floats (metres,
  // relative to the floating origin).
  void drawPart(const PartInstance& p, float alpha = 1.0f, float tint = 0.0f,
                foundry::compat::Color tintColor = {255, 255, 255, 255}, int state = 0,
                const foundry::compat::Matrix* frame = nullptr);
  // The same, moved by `extra` (metres, in the part's lattice) before the frame: an oar sweeping as you row.
  void drawPartMoved(const PartInstance& p, foundry::compat::Matrix extra, const foundry::compat::Matrix& frame,
                     int state = 0);
  // Everything in the scene except `hidden` (sorted ids), with `highlight` (sorted) drawn tinted.
  void drawScene(const Scene& scene, const std::vector<PartId>& hidden, const std::vector<PartId>& highlight,
                 PartId hover);
  void drawBoxOutline(const TickBox& box, foundry::compat::Color c);

  // The model matrix that puts part type `def` at `pos` (ticks) turned by `rot`, in metres.
  foundry::compat::Matrix partMatrix(PartIndex def, IVec3 pos, Orientation rot) const;
  // The same in a lattice of its own (no floating origin): for parts drawn through a frame.
  foundry::compat::Matrix partMatrixLocal(PartIndex def, IVec3 pos, Orientation rot) const;
  foundry::compat::Color colorOf(ColorIndex c, MaterialIndex m) const;

  // Any GPU-resident mesh with the lit shader, optionally textured (texture x colour).
  void drawMesh(const foundry::compat::Mesh& m, foundry::compat::Matrix t, foundry::compat::Color c, float spec,
                const foundry::compat::Texture2D* tex = nullptr);
  // Something in the sky (the sun, the moon, stars): lit by `L` alone and never fogged. Draw it first, far away.
  void drawSky(const foundry::compat::Mesh& m, foundry::compat::Matrix t, foundry::compat::Color c, const Lighting& L);
  // A mesh with a colour per vertex (multiplied by `tint`).
  void drawBatch(const foundry::compat::Mesh& m, foundry::compat::Matrix t, float spec,
                 foundry::compat::Color tint = {255, 255, 255, 255});
  // A terrain mesh (vertex colours; UVs count studs and plates) with the two-tile texture `tiles`: stud | plate side,
  // moved by `t` (a chunk's mesh is made relative to its corner).
  void drawTerrain(const foundry::compat::Mesh& m, const foundry::compat::Texture2D& tiles, float spec,
                   foundry::compat::Matrix t);

  // A floating origin, for survival worlds thousands of km across: everything is drawn relative to this point (whole
  // ticks, on the ground plane), so positions near the camera stay small and precise in floats. The camera, lamps and
  // matrices handed in are already relative to it; parts and outlines (in ticks) are moved here. 0 in the editor.
  void setOrigin(std::int64_t xTicks, std::int64_t zTicks) { origin_ = {xTicks, 0, zTicks}; }
  IVec3 originTicks() const { return origin_; }
  DVec3 originM() const { return toMeters(origin_); }
  // A point in the world (metres) where the renderer draws it.
  foundry::compat::Vector3 rel(DVec3 m) const {
    const DVec3 o = originM();
    return {float(m.x - o.x), float(m.y - o.y), float(m.z - o.z)};
  }

  // Is any of this box (or sphere), in metres, inside the camera's view and within the view distance?
  bool inView(foundry::compat::Vector3 lo, foundry::compat::Vector3 hi) const;
  bool inView(foundry::compat::Vector3 centre, float radius) const;
  // Does this sphere (metres) throw a sun shadow into the shadowed area round the camera? False with shadows off.
  bool castsShadow(foundry::compat::Vector3 centre, float radius) const;
  // Could the shadow of this sphere (a thing about as tall as it is wide) reach the camera's view? For things out of
  // view: most behind the camera throw their shadows behind it too, and aren't worth drawing into the map.
  bool shadowReachesView(foundry::compat::Vector3 centre, float radius) const;
  bool shadowsOn() const { return shadowOn_; }

  // How the draws of the thing being drawn cast sun shadows: not at all, as well as being drawn, or only into the
  // shadow map (out of view).
  enum class Cast : unsigned char { None, Also, Only };
  // A thing about to be drawn (a chunk, a tree, an animal, a boat): whether to draw it at all, because it's in view or
  // it shades the ground round the camera, and how its draws cast until this goes out of scope. Use it in place of
  // inView() for anything solid:  const BrickRenderer::Thing th(r, lo, hi); if (!th) continue;
  class Thing {
   public:
    Thing(BrickRenderer& r, foundry::compat::Vector3 lo, foundry::compat::Vector3 hi);
    Thing(BrickRenderer& r, foundry::compat::Vector3 centre, float radius);
    ~Thing() { r_.cast_ = prev_; }
    Thing(const Thing&) = delete;
    Thing& operator=(const Thing&) = delete;
    explicit operator bool() const { return draw_; }
    bool seen() const { return seen_; }  // in view (not just its shadow)

   private:
    void decide(bool seen, bool casts);
    BrickRenderer& r_;
    Cast prev_;
    bool draw_ = false, seen_ = false;
  };
  const ViewSettings& view() const { return view_; }
  foundry::compat::Vector3 cameraPosition() const { return camPos_; }

  std::size_t drawCalls() const { return drawCalls_; }
  // For draws made outside this class (the water): count them in the stats.
  void countDraw(std::size_t triangles) {
    ++drawCalls_;
    triangles_ += triangles;
  }
  std::size_t triangles() const { return triangles_; }

 private:
  struct LayerMesh {
    foundry::compat::Mesh near{}, far{};
    bool hasNear = false, hasFar = false;
  };
  struct PartMesh {
    foundry::compat::Mesh near{}, far{};
    bool hasNear = false, hasFar = false;
    std::vector<LayerMesh> layers;  // PartDef::layers
  };
  void drawPartAt(const PartInstance& p, foundry::compat::Matrix t, float alpha, float tint,
                  foundry::compat::Color tintColor, int state);
  void drawMeshAt(const foundry::compat::Mesh& m, foundry::compat::Matrix t, foundry::compat::Color c, float spec);
  // DrawMesh, casting a shadow as the current Thing says.
  void submit(const foundry::compat::Mesh& m, const foundry::compat::Material& mat, foundry::compat::Matrix t);
  void aimShadows(const foundry::compat::Camera3D& cam, const ViewSettings& view, const Lighting& L);
  void setLitUniforms(const Lighting& L, bool withFog);
  void cullPlanes(const foundry::compat::Camera3D& cam, const ViewSettings& view);
  Lighting lighting_;
  // The lighting uniforms every lit shader shares.
  struct LitShader {
    foundry::compat::Shader shader{};
    foundry::compat::Material mat{};
    int locView = -1, locSpec = -1, locLight = -1, locLightCol = -1, locFill = -1, locFillCol = -1, locAmbSky = -1,
        locAmbGround = -1, locFog = -1, locFogParam = -1, locNLamps = -1, locLampPos = -1, locLampCol = -1,
        locLampDir = -1;
    bool ok = false;
    bool load(const char* vs, const char* fs);
    void setLighting(const ViewSettings& view, const Lighting& L, foundry::compat::Vector3 camPos);
    void unload();
  };
  void drawWith(LitShader& s, const foundry::compat::Mesh& m, foundry::compat::Matrix t, foundry::compat::Color c,
                float spec, const foundry::compat::Texture2D* tex);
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
  LitShader batch_, terrain_;
  float planes_[6][4] = {};  // the view volume: a x + b y + c z + d >= 0 inside
  // The shadowed area: a sphere, and the way the light travels.
  bool shadowOn_ = false;
  foundry::compat::Vector3 shadowC_{}, shadowD_{0, -1, 0};
  float shadowR_ = 0;
  Cast cast_ = Cast::None;
  foundry::compat::Vector3 camPos_{};
  IVec3 origin_{};
  ViewSettings view_;
  std::size_t drawCalls_ = 0, triangles_ = 0;
  bool ready_ = false;
};

}  // namespace pb
