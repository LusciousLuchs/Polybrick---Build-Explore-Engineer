// The part library: connector types and rules, materials, colours and part definitions, loaded from a data pack.
// See docs/ARCHITECTURE.md, section 2. Read-only once loaded; construction data refers to it by index at runtime and
// by id string in saved files.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/Lattice.hpp"

namespace pb {

// A connector's outward direction: one of the six axis directions.
enum class Dir : std::uint8_t { PosX, NegX, PosY, NegY, PosZ, NegZ };

constexpr IVec3 dirVector(Dir d) {
  switch (d) {
    case Dir::PosX: return {1, 0, 0};
    case Dir::NegX: return {-1, 0, 0};
    case Dir::PosY: return {0, 1, 0};
    case Dir::NegY: return {0, -1, 0};
    case Dir::PosZ: return {0, 0, 1};
    case Dir::NegZ: return {0, 0, -1};
  }
  return {0, 1, 0};
}
constexpr Dir dirFromVector(IVec3 v) {
  if (v.x > 0) return Dir::PosX;
  if (v.x < 0) return Dir::NegX;
  if (v.y > 0) return Dir::PosY;
  if (v.y < 0) return Dir::NegY;
  if (v.z > 0) return Dir::PosZ;
  return Dir::NegZ;
}
constexpr Dir opposite(Dir d) { return static_cast<Dir>(static_cast<int>(d) ^ 1); }
constexpr Dir rotate(Orientation o, Dir d) { return dirFromVector(o.apply(dirVector(d))); }
const char* dirName(Dir d);  // "+x", "-y", ...

enum class JointKind : std::uint8_t { Rigid, Revolute, Prismatic, Spherical };

using PartIndex = std::uint32_t;
using ConnTypeIndex = std::uint16_t;
using ColorIndex = std::uint16_t;
using MaterialIndex = std::uint16_t;
inline constexpr PartIndex kNoPart = 0xFFFFFFFFu;
inline constexpr std::uint16_t kNone16 = 0xFFFFu;

struct ConnectorType {
  std::string id, name;
  int keepoutRadius = 0;  // ticks: the solid volume a connector of this type pushes into a mating part (a stud)
  int keepoutDepth = 0;
};

struct ConnectionRule {
  ConnTypeIndex a = 0, b = 0;
  JointKind kind = JointKind::Rigid;
  float strength = 1.0f;
};

struct ConnectorDef {
  ConnTypeIndex type = 0;
  IVec3 pos;               // ticks, part-local; a stud's is the centre of its base
  Dir dir = Dir::PosY;     // pointing out of the part
  std::uint16_t length = 0;
};

struct ColorDef {
  std::string id, name;
  std::uint8_t r = 255, g = 255, b = 255;
};

struct MaterialDef {
  std::string id, name;
  float density = 1, friction = 0.4f, strength = 1;
  float roughness = 0.3f, metallic = 0, opacity = 1;
  // Natural materials (wood, stone, metal) show their own colour and can't be painted.
  bool paintable = true;
  std::uint8_t r = 200, g = 200, b = 200;
};

struct PaletteDef {
  std::string id;
  std::vector<ColorIndex> colors;
};

// An extra mesh drawn with a part in a fixed colour (a sail's cloth, iron fittings), shown always or only in one of
// the part's states.
struct MeshLayer {
  std::string mesh, meshFar;              // paths relative to the game root
  std::uint8_t r = 255, g = 255, b = 255;
  int when = -1;                          // index into PartDef::states; -1: in every state
};

// What a part does beyond being built with, for the game that uses it: "rudder", "oar", "sail", "anchor" (boats; see
// src/survival/Vessel.hpp). Empty for ordinary bricks.
struct PartFunction {
  std::string kind;
  DVec3 a, b;                             // ticks, part-local: points that matter to the kind
  float area = 0;                         // square metres
  float length = 0;                       // metres
};

struct PartDef {
  std::string id, name, category, description;
  std::vector<std::string> tags;
  TickBox bounds;                         // ticks, part-local, from the origin
  std::vector<ConnectorDef> connectors;
  std::vector<TickBox> solids;            // collision boxes, ticks, part-local
  std::string mesh, meshFar;              // paths relative to the game root
  std::vector<MeshLayer> layers;          // more meshes in fixed colours
  std::vector<std::string> states;        // looks it can switch between (a sail: furled, set); first is the default
  PartFunction function;
  float massGrams = 0;
  std::vector<MaterialIndex> materials;   // allowed; first is the default
  std::vector<ColorIndex> colors;         // allowed
  int strength = 1;
  PartIndex mirror = kNoPart;
};

class PartLibrary {
 public:
  // Loads a data pack folder: connectors.json, materials.json, colors.json and every parts/*.json.
  // Returns false and describes every problem in `errors` (one per line) if anything is invalid.
  bool loadPack(const std::string& dir, std::string& errors);

  std::size_t partCount() const { return parts_.size(); }
  const PartDef& part(PartIndex i) const { return parts_[i]; }
  const std::vector<PartDef>& parts() const { return parts_; }
  PartIndex findPart(std::string_view id) const;

  std::size_t connectorTypeCount() const { return connTypes_.size(); }
  const ConnectorType& connectorType(ConnTypeIndex i) const { return connTypes_[i]; }
  ConnTypeIndex findConnectorType(std::string_view id) const;
  // The rule that joins connectors of types a and b, in either order, or nullptr.
  const ConnectionRule* rule(ConnTypeIndex a, ConnTypeIndex b) const;

  std::size_t colorCount() const { return colors_.size(); }
  const ColorDef& color(ColorIndex i) const { return colors_[i]; }
  ColorIndex findColor(std::string_view id) const;

  std::size_t materialCount() const { return materials_.size(); }
  const MaterialDef& material(MaterialIndex i) const { return materials_[i]; }
  MaterialIndex findMaterial(std::string_view id) const;

  // Categories in the order parts first use them.
  const std::vector<std::string>& categories() const { return categories_; }

 private:
  bool loadConnectors(const std::string& path, std::string& errors);
  bool loadMaterials(const std::string& path, std::string& errors);
  bool loadColors(const std::string& path, std::string& errors);
  bool loadParts(const std::string& path, std::string& errors, std::vector<std::string>& mirrors);

  std::vector<ConnectorType> connTypes_;
  std::vector<ConnectionRule> rules_;
  std::vector<MaterialDef> materials_;
  std::vector<ColorDef> colors_;
  std::vector<PaletteDef> palettes_;
  std::vector<PartDef> parts_;
  std::vector<std::string> categories_;
  std::unordered_map<std::string, PartIndex> partIds_;
  std::unordered_map<std::string, ConnTypeIndex> connIds_;
  std::unordered_map<std::string, ColorIndex> colorIds_;
  std::unordered_map<std::string, MaterialIndex> materialIds_;
};

}  // namespace pb
