#include "core/blueprint/Blueprint.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "core/util/Json.hpp"

namespace pb {

Blueprint blueprintFromScene(const Scene& scene, std::span<const PartId> ids, BlueprintMeta meta) {
  Blueprint bp;
  bp.meta = std::move(meta);
  if (ids.empty()) {
    bp.parts = scene.parts();
  } else {
    for (PartId id : ids)
      if (const PartInstance* p = scene.find(id)) bp.parts.push_back(*p);
  }
  std::sort(bp.parts.begin(), bp.parts.end(), [](const PartInstance& a, const PartInstance& b) { return a.id < b.id; });
  return bp;
}

namespace {

// Builds a table of names in first-use order and returns each name's index.
struct Table {
  std::vector<std::string> names;
  std::map<std::string, std::int64_t> index;
  std::int64_t add(const std::string& n) {
    auto it = index.find(n);
    if (it != index.end()) return it->second;
    index[n] = std::int64_t(names.size());
    names.push_back(n);
    return std::int64_t(names.size()) - 1;
  }
};

void writeStrings(json::Writer& w, const std::vector<std::string>& v) {
  w.beginArray();
  for (const std::string& s : v) w.value(s);
  w.endArray();
}

}  // namespace

std::string writeBlueprint(const Blueprint& bp, const PartLibrary& lib) {
  // Rows in id order; missing parts keep their saved ids and slot in among the others.
  struct Row {
    std::int64_t v[9];
  };
  Table parts, colors, materials;
  std::vector<Row> rows;
  for (const PartInstance& p : bp.parts)
    rows.push_back({{p.id, parts.add(lib.part(p.def).id), p.frame, p.pos.x, p.pos.y, p.pos.z, p.rot.index(),
                     colors.add(lib.color(p.color).id), materials.add(lib.material(p.material).id)}});
  for (const MissingPart& m : bp.missing) {
    Row r;
    std::copy(m.row, m.row + 9, r.v);
    r.v[1] = parts.add(m.partId);
    r.v[7] = colors.add(m.colorId);
    r.v[8] = materials.add(m.materialId);
    rows.push_back(r);
  }
  std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.v[0] < b.v[0]; });

  // Connections among the saved parts, recomputed from geometry in a scratch scene.
  Scene scratch(lib);
  PlacementOptions loose;
  loose.requireConnection = false;
  for (const PartInstance& p : bp.parts) scratch.addPart(p, loose);
  std::vector<std::array<std::int64_t, 4>> conns;
  for (const PartInstance& p : bp.parts)
    for (const Connection& c : scratch.connectionsOf(p.id))
      if (c.a == p.id) conns.push_back({c.a, c.connA, c.b, c.connB});
  std::sort(conns.begin(), conns.end());

  json::Writer w;
  w.beginObject();
  w.newline().key("format").value("polybrick.blueprint");
  w.key("version").value(kBlueprintVersion);
  w.key("game").value(bp.game);
  w.newline().key("meta").beginObject();
  w.key("name").value(bp.meta.name);
  w.key("author").value(bp.meta.author);
  w.key("category").value(bp.meta.category);
  w.key("description").value(bp.meta.description);
  w.key("created").value(bp.meta.created);
  w.key("tags");
  writeStrings(w, bp.meta.tags);
  w.endObject();
  w.newline().key("parts_table");
  writeStrings(w, parts.names);
  w.newline().key("colors_table");
  writeStrings(w, colors.names);
  w.newline().key("materials_table");
  writeStrings(w, materials.names);
  w.newline().key("frames").beginArray().beginObject();
  w.key("id").value(0).key("parent").value(-1);
  w.key("pos").beginArray().value(0).value(0).value(0).endArray();
  w.key("rot").beginArray().value(0).value(0).value(0).value(1).endArray();
  w.endObject().endArray();
  w.newline().key("parts").beginArray();
  for (const Row& r : rows) {
    w.newline().beginArray();
    for (std::int64_t v : r.v) w.value(v);
    w.endArray();
  }
  w.newline().endArray();
  w.newline().key("connections").beginArray();
  for (const auto& c : conns) {
    w.newline().beginArray();
    for (std::int64_t v : c) w.value(v);
    w.endArray();
  }
  w.newline().endArray();
  w.newline().key("sections").raw(bp.sectionsJson.empty() ? "{}" : bp.sectionsJson);
  w.newline().endObject();
  return w.text() + "\n";
}

bool readBlueprint(std::string_view text, const PartLibrary& lib, Blueprint& out, std::string& errors) {
  json::Document doc;
  if (!doc.parse(text, "blueprint", errors)) return false;
  json::Value root = doc.root();
  if (root.str("format") != "polybrick.blueprint") {
    errors += "not a PolyBrick blueprint\n";
    return false;
  }
  std::int64_t version = root.integer("version", 0);
  if (version > kBlueprintVersion) {
    errors += "made by a newer version of PolyBrick (blueprint version " + std::to_string(version) + ")\n";
    return false;
  }
  if (version < 1) {
    errors += "missing or invalid blueprint version\n";
    return false;
  }
  out = Blueprint{};
  out.game = root.str("game");
  json::Value m = root.get("meta");
  out.meta.name = m.str("name");
  out.meta.author = m.str("author");
  out.meta.category = m.str("category");
  out.meta.description = m.str("description");
  out.meta.created = m.str("created");
  for (json::Value t : m.get("tags").items()) out.meta.tags.emplace_back(t.asString());

  std::vector<std::string> partNames, colorNames, materialNames;
  for (json::Value v : root.get("parts_table").items()) partNames.emplace_back(v.asString());
  for (json::Value v : root.get("colors_table").items()) colorNames.emplace_back(v.asString());
  for (json::Value v : root.get("materials_table").items()) materialNames.emplace_back(v.asString());

  std::size_t before = errors.size();
  for (json::Value row : root.get("parts").items()) {
    std::int64_t r[9];
    if (!row.ints(r, 9) || r[1] < 0 || std::size_t(r[1]) >= partNames.size() || r[7] < 0 ||
        std::size_t(r[7]) >= colorNames.size() || r[8] < 0 || std::size_t(r[8]) >= materialNames.size() || r[6] < 0 ||
        r[6] >= Orientation::kCount || r[0] <= 0 || r[2] != 0) {
      errors += "a part row is malformed\n";
      continue;
    }
    PartIndex def = lib.findPart(partNames[std::size_t(r[1])]);
    ColorIndex col = lib.findColor(colorNames[std::size_t(r[7])]);
    MaterialIndex mat = lib.findMaterial(materialNames[std::size_t(r[8])]);
    if (def == kNoPart || col == kNone16 || mat == kNone16) {
      MissingPart mp;
      mp.partId = partNames[std::size_t(r[1])];
      mp.colorId = colorNames[std::size_t(r[7])];
      mp.materialId = materialNames[std::size_t(r[8])];
      std::copy(r, r + 9, mp.row);
      out.missing.push_back(mp);
      continue;
    }
    out.parts.push_back({PartId(r[0]), def, FrameId(r[2]), {r[3], r[4], r[5]}, Orientation::fromIndex(int(r[6])), col, mat, 0});
  }
  json::Value sections = root.get("sections");
  out.sectionsJson = sections.isObject() ? json::toText(sections) : "{}";
  return errors.size() == before;
}

bool saveBlueprintFile(const std::string& path, const Blueprint& bp, const PartLibrary& lib, std::string& errors) {
  std::string text = writeBlueprint(bp, lib);
  std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary);
    if (!f || !(f << text)) {
      errors += path + ": can't write\n";
      return false;
    }
  }
  std::remove(path.c_str());
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    errors += path + ": can't replace the old file\n";
    return false;
  }
  return true;
}

bool loadBlueprintFile(const std::string& path, const PartLibrary& lib, Blueprint& out, std::string& errors) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    errors += path + ": can't open\n";
    return false;
  }
  std::stringstream ss;
  ss << f.rdbuf();
  std::string e;
  bool ok = readBlueprint(ss.str(), lib, out, e);
  if (!ok) errors += path + ": " + e;
  return ok;
}

}  // namespace pb
