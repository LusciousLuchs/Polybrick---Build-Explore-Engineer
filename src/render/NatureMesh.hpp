// The part of NatureRenderer that needs no GPU: how a feature looks through the year, and merging features' models
// into one mesh. The s&box port's reference printer (sbox/tools/pbref.cpp) builds this file too, so the C# port
// (sbox/Code/Core/Game/NatureMesh.cs) can be compared with it byte for byte.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "compat/raymath.hpp"
#include "core/Lattice.hpp"
#include "world/WorldGen.hpp"

namespace pb::nature {

// A model of a feature or station: one colour group of its OBJ files.
struct Model {
  int mesh = -1;
  foundry::compat::Color color{255, 255, 255, 255};
  bool leaves = false;                       // changes colour (or falls) with the seasons
  std::uint8_t seasons = world::kAllSeasons;  // only there in these (berries)
};

// One OBJ file's triangles: positions and normals (3 floats a vertex) and, when the file has vertex colours, a grey
// per vertex (0..255) that multiplies the model's colour (foliage is dark inside and light at the tips).
struct Arrays {
  std::vector<float> pos, nrm;
  std::vector<std::uint8_t> shade;
};
bool loadObjArrays(const std::string& path, Arrays& out);

foundry::compat::Color mix(foundry::compat::Color a, foundry::compat::Color b, float t);

// A model's colour on a feature today; false if it isn't there (fallen leaves, berries out of season).
bool look(const world::FeatureDef& d, const Model& m, const world::Feature& f, foundry::compat::Color& c);

// Where a feature stands, relative to `o` (the renderer's origin, or a chunk's corner for a merged mesh).
foundry::compat::Matrix featureMatrix(const world::Feature& f, DVec3 o);

// Adds one model of a feature, placed relative to `corner` and coloured `c` (times its shade), to a merged mesh.
void append(const Arrays& a, const world::Feature& f, DVec3 corner, foundry::compat::Color c, std::vector<float>& pos,
            std::vector<float>& nrm, std::vector<std::uint8_t>& col);

}  // namespace pb::nature
