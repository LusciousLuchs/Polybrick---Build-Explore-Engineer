// Blueprints: saved constructions, in the versioned JSON format of docs/ARCHITECTURE.md, section 5.
//
// Version 1 stores metadata, id tables, parts (id, part, frame, position, orientation, colour, material), one frame,
// the connections (written for tools and later versions; connections are re-found from geometry on load), and
// "sections" for later systems. Sections and parts this build doesn't know are carried through unchanged.
#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/assembly/Scene.hpp"

namespace pb {

inline constexpr int kBlueprintVersion = 1;

struct BlueprintMeta {
  std::string name, author, category, description, created;
  std::vector<std::string> tags;
};

// A part whose id the loaded library doesn't have (for example, from an uninstalled mod).
// Kept exactly as saved, so saving the blueprint again doesn't lose it.
struct MissingPart {
  std::string partId, colorId, materialId;
  std::int64_t row[9] = {};  // the saved row: id, part, frame, x, y, z, orientation, colour, material
};

struct Blueprint {
  BlueprintMeta meta;
  std::string game = "0.1.0";
  std::vector<PartInstance> parts;     // positions in ticks, ids as saved
  std::vector<MissingPart> missing;
  std::string sectionsJson = "{}";     // the "sections" object, as JSON text
};

// Copies parts from a scene (all of them if `ids` is empty), ordered by id.
Blueprint blueprintFromScene(const Scene& scene, std::span<const PartId> ids, BlueprintMeta meta);

// Writes and reads blueprint text. Writing the result of a read gives back the same bytes.
std::string writeBlueprint(const Blueprint& bp, const PartLibrary& lib);
bool readBlueprint(std::string_view text, const PartLibrary& lib, Blueprint& out, std::string& errors);

bool saveBlueprintFile(const std::string& path, const Blueprint& bp, const PartLibrary& lib, std::string& errors);
bool loadBlueprintFile(const std::string& path, const PartLibrary& lib, Blueprint& out, std::string& errors);

}  // namespace pb
