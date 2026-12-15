#include "core/parts/PartLibrary.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>

#include "core/util/Json.hpp"

namespace pb {

const char* dirName(Dir d) {
  static const char* names[] = {"+x", "-x", "+y", "-y", "+z", "-z"};
  return names[static_cast<int>(d)];
}

namespace {

bool parseDir(std::string_view s, Dir& out) {
  static const char* names[] = {"+x", "-x", "+y", "-y", "+z", "-z"};
  for (int i = 0; i < 6; ++i)
    if (s == names[i]) {
      out = static_cast<Dir>(i);
      return true;
    }
  return false;
}

bool parseJoint(std::string_view s, JointKind& out) {
  if (s == "rigid") out = JointKind::Rigid;
  else if (s == "revolute") out = JointKind::Revolute;
  else if (s == "prismatic") out = JointKind::Prismatic;
  else if (s == "spherical") out = JointKind::Spherical;
  else return false;
  return true;
}

bool parseHexColor(std::string_view s, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) {
  if (s.size() != 7 || s[0] != '#') return false;
  auto hex = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  int v[6];
  for (int i = 0; i < 6; ++i)
    if ((v[i] = hex(s[i + 1])) < 0) return false;
  r = std::uint8_t(v[0] * 16 + v[1]);
  g = std::uint8_t(v[2] * 16 + v[3]);
  b = std::uint8_t(v[4] * 16 + v[5]);
  return true;
}

bool inside(const TickBox& outer, IVec3 p) {
  return p.x >= outer.min.x && p.x <= outer.max.x && p.y >= outer.min.y && p.y <= outer.max.y && p.z >= outer.min.z &&
         p.z <= outer.max.z;
}
bool contains(const TickBox& outer, const TickBox& b) { return inside(outer, b.min) && inside(outer, b.max); }

// Checks a file's "format" and "version" header.
bool checkHeader(const json::Value& root, const char* format, const std::string& path, std::string& errors) {
  if (root.str("format") != format) {
    errors += path + ": expected \"format\": \"" + format + "\"\n";
    return false;
  }
  if (root.integer("version", 0) != 1) {
    errors += path + ": unsupported version (this build reads version 1)\n";
    return false;
  }
  return true;
}

}  // namespace

PartIndex PartLibrary::findPart(std::string_view id) const {
  auto it = partIds_.find(std::string(id));
  return it == partIds_.end() ? kNoPart : it->second;
}
ConnTypeIndex PartLibrary::findConnectorType(std::string_view id) const {
  auto it = connIds_.find(std::string(id));
  return it == connIds_.end() ? kNone16 : it->second;
}
ColorIndex PartLibrary::findColor(std::string_view id) const {
  auto it = colorIds_.find(std::string(id));
  return it == colorIds_.end() ? kNone16 : it->second;
}
MaterialIndex PartLibrary::findMaterial(std::string_view id) const {
  auto it = materialIds_.find(std::string(id));
  return it == materialIds_.end() ? kNone16 : it->second;
}
const ConnectionRule* PartLibrary::rule(ConnTypeIndex a, ConnTypeIndex b) const {
  for (const ConnectionRule& r : rules_)
    if ((r.a == a && r.b == b) || (r.a == b && r.b == a)) return &r;
  return nullptr;
}

bool PartLibrary::loadPack(const std::string& dir, std::string& errors) {
  namespace fs = std::filesystem;
  std::size_t before = errors.size();
  loadConnectors(dir + "/connectors.json", errors);
  loadMaterials(dir + "/materials.json", errors);
  loadColors(dir + "/colors.json", errors);
  if (errors.size() != before) return false;  // parts refer to all three

  std::vector<std::string> files;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir + "/parts", ec))
    if (e.is_regular_file() && e.path().extension() == ".json") files.push_back(e.path().generic_string());
  if (ec) errors += dir + "/parts: " + ec.message() + "\n";
  std::sort(files.begin(), files.end());  // load order, and so part indexes, never depend on the file system
  std::vector<std::string> mirrors;
  for (const std::string& f : files) loadParts(f, errors, mirrors);

  for (std::size_t i = 0; i < parts_.size(); ++i) {
    PartIndex m = mirrors[i].empty() ? PartIndex(i) : findPart(mirrors[i]);
    if (m == kNoPart) errors += parts_[i].id + ": mirror part \"" + mirrors[i] + "\" does not exist\n";
    parts_[i].mirror = m;
  }
  if (parts_.empty() && errors.size() == before) errors += dir + ": no parts found\n";
  return errors.size() == before;
}

bool PartLibrary::loadConnectors(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  json::Value root = doc.root();
  if (!checkHeader(root, "polybrick.connectors", path, errors)) return false;
  bool ok = true;
  for (json::Value t : root.get("types").items()) {
    ConnectorType ct;
    ct.id = t.str("id");
    ct.name = t.str("name", ct.id);
    json::Value k = t.get("keepout");
    ct.keepoutRadius = int(k.integer("radius", 0));
    ct.keepoutDepth = int(k.integer("depth", 0));
    if (ct.id.empty() || connIds_.count(ct.id)) {
      errors += path + ": connector type with a missing or repeated id \"" + ct.id + "\"\n";
      ok = false;
      continue;
    }
    connIds_[ct.id] = ConnTypeIndex(connTypes_.size());
    connTypes_.push_back(ct);
  }
  for (json::Value r : root.get("rules").items()) {
    ConnectionRule rule;
    rule.a = findConnectorType(r.str("a"));
    rule.b = findConnectorType(r.str("b"));
    rule.strength = float(r.number("strength", 1.0));
    if (rule.a == kNone16 || rule.b == kNone16 || !parseJoint(r.str("joint"), rule.kind)) {
      errors += path + ": rule " + r.str("a") + " + " + r.str("b") + " names an unknown type or joint\n";
      ok = false;
      continue;
    }
    rules_.push_back(rule);
  }
  return ok;
}

bool PartLibrary::loadMaterials(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  json::Value root = doc.root();
  if (!checkHeader(root, "polybrick.materials", path, errors)) return false;
  bool ok = true;
  for (json::Value m : root.get("materials").items()) {
    MaterialDef md;
    md.id = m.str("id");
    md.name = m.str("name", md.id);
    md.density = float(m.number("density", 1));
    md.friction = float(m.number("friction", 0.4));
    md.strength = float(m.number("strength", 1));
    json::Value r = m.get("render");
    md.roughness = float(r.number("roughness", 0.3));
    md.metallic = float(r.number("metallic", 0));
    md.opacity = float(r.number("opacity", 1));
    md.paintable = m.get("paintable").asBool(true);
    std::int64_t rgb[3] = {200, 200, 200};
    if (m.get("color").exists() && !m.get("color").ints(rgb, 3)) {
      errors += path + ": material " + md.id + ": color must be [r, g, b]\n";
      ok = false;
    }
    md.r = std::uint8_t(std::clamp<std::int64_t>(rgb[0], 0, 255));
    md.g = std::uint8_t(std::clamp<std::int64_t>(rgb[1], 0, 255));
    md.b = std::uint8_t(std::clamp<std::int64_t>(rgb[2], 0, 255));
    if (md.id.empty() || materialIds_.count(md.id)) {
      errors += path + ": material with a missing or repeated id \"" + md.id + "\"\n";
      ok = false;
      continue;
    }
    materialIds_[md.id] = MaterialIndex(materials_.size());
    materials_.push_back(md);
  }
  return ok;
}

bool PartLibrary::loadColors(const std::string& path, std::string& errors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  json::Value root = doc.root();
  if (!checkHeader(root, "polybrick.colors", path, errors)) return false;
  bool ok = true;
  for (json::Value c : root.get("colors").items()) {
    ColorDef cd;
    cd.id = c.str("id");
    cd.name = c.str("name", cd.id);
    if (cd.id.empty() || colorIds_.count(cd.id) || !parseHexColor(c.str("rgb"), cd.r, cd.g, cd.b)) {
      errors += path + ": colour \"" + cd.id + "\" has a missing or repeated id, or an rgb that is not #rrggbb\n";
      ok = false;
      continue;
    }
    colorIds_[cd.id] = ColorIndex(colors_.size());
    colors_.push_back(cd);
  }
  for (json::Value p : root.get("palettes").items()) {
    PaletteDef pd;
    pd.id = p.str("id");
    for (json::Value c : p.get("colors").items()) {
      ColorIndex ci = findColor(c.asString());
      if (ci == kNone16) {
        errors += path + ": palette " + pd.id + " names unknown colour \"" + std::string(c.asString()) + "\"\n";
        ok = false;
      } else {
        pd.colors.push_back(ci);
      }
    }
    palettes_.push_back(pd);
  }
  return ok;
}

bool PartLibrary::loadParts(const std::string& path, std::string& errors, std::vector<std::string>& mirrors) {
  json::Document doc;
  if (!doc.loadFile(path, errors)) return false;
  json::Value root = doc.root();
  if (!checkHeader(root, "polybrick.parts", path, errors)) return false;
  bool ok = true;
  for (json::Value p : root.get("parts").items()) {
    PartDef d;
    d.id = p.str("id");
    std::string where = path + ": part \"" + d.id + "\": ";
    std::size_t before = errors.size();
    auto fail = [&](const std::string& msg) { errors += where + msg + "\n"; };

    if (d.id.empty() || d.id.find(':') == std::string::npos) fail("id must be namespaced, like pb:brick_2x4");
    if (partIds_.count(d.id)) fail("repeated id");
    d.name = p.str("name", d.id);
    d.category = p.str("category", "Other");
    d.description = p.str("description");
    for (json::Value t : p.get("tags").items()) d.tags.emplace_back(t.asString());

    IVec3 size;
    if (!p.get("size").vec3(size) || size.x <= 0 || size.y <= 0 || size.z <= 0) fail("size must be three positive integers");
    d.bounds = {{0, 0, 0}, size};

    for (json::Value s : p.get("solids").items()) {
      std::int64_t v[6];
      if (!s.ints(v, 6)) {
        fail("each solid must be six integers: min x, y, z, max x, y, z");
        continue;
      }
      TickBox b{{v[0], v[1], v[2]}, {v[3], v[4], v[5]}};
      if (b.min.x >= b.max.x || b.min.y >= b.max.y || b.min.z >= b.max.z || !contains(d.bounds, b))
        fail("a solid box is empty or sticks out of the part's size");
      d.solids.push_back(b);
    }
    if (d.solids.empty()) fail("needs at least one solid box");

    for (json::Value c : p.get("connectors").items()) {
      ConnectorDef cd;
      cd.type = findConnectorType(c.str("type"));
      if (cd.type == kNone16) fail("connector type \"" + c.str("type") + "\" does not exist");
      if (!c.get("pos").vec3(cd.pos) || !inside(d.bounds, cd.pos)) fail("a connector position is missing or outside the part");
      if (!parseDir(c.str("dir"), cd.dir)) fail("a connector dir must be one of +x -x +y -y +z -z");
      cd.length = std::uint16_t(c.integer("length", 0));
      d.connectors.push_back(cd);
    }

    d.mesh = p.str("mesh");
    d.meshFar = p.str("mesh_far", d.mesh);
    if (d.mesh.empty()) fail("needs a mesh");
    for (json::Value st : p.get("states").items()) d.states.emplace_back(st.asString());
    for (json::Value l : p.get("layers").items()) {
      MeshLayer ml;
      ml.mesh = l.str("mesh");
      ml.meshFar = l.str("mesh_far", ml.mesh);
      if (ml.mesh.empty()) fail("a layer needs a mesh");
      std::int64_t rgb[3] = {255, 255, 255};
      if (l.get("color").exists() && !l.get("color").ints(rgb, 3)) fail("a layer's color must be three integers");
      ml.r = std::uint8_t(std::clamp<std::int64_t>(rgb[0], 0, 255));
      ml.g = std::uint8_t(std::clamp<std::int64_t>(rgb[1], 0, 255));
      ml.b = std::uint8_t(std::clamp<std::int64_t>(rgb[2], 0, 255));
      const std::string when = l.str("when");
      if (!when.empty()) {
        auto it = std::find(d.states.begin(), d.states.end(), when);
        if (it == d.states.end()) fail("a layer shows in state \"" + when + "\", which the part doesn't list in states");
        else ml.when = int(it - d.states.begin());
      }
      d.layers.push_back(std::move(ml));
    }
    json::Value fn = p.get("function");
    if (fn.exists()) {
      d.function.kind = fn.str("kind");
      if (d.function.kind.empty()) fail("a function needs a kind");
      auto point = [&](const char* key, DVec3& out) {
        json::Value v = fn.get(key);
        if (!v.exists()) return;
        double xyz[3];
        std::size_t n = 0;
        for (json::Value c : v.items())
          if (n < 3) xyz[n++] = c.asNumber(0);
        if (n != 3) fail(std::string("function.") + key + " must be three numbers");
        else out = {xyz[0], xyz[1], xyz[2]};
      };
      point("a", d.function.a);
      point("b", d.function.b);
      d.function.area = float(fn.number("area", 0));
      d.function.length = float(fn.number("length", 0));
    }
    d.massGrams = float(p.number("mass_g", 0));
    if (d.massGrams <= 0) fail("mass_g must be positive");
    for (json::Value m : p.get("materials").items()) {
      MaterialIndex mi = findMaterial(m.asString());
      if (mi == kNone16) fail("material \"" + std::string(m.asString()) + "\" does not exist");
      else d.materials.push_back(mi);
    }
    if (d.materials.empty()) fail("needs at least one material");

    json::Value colors = p.get("colors");
    if (colors.isString()) {
      auto it = std::find_if(palettes_.begin(), palettes_.end(), [&](const PaletteDef& pd) { return pd.id == colors.asString(); });
      if (it == palettes_.end()) fail("palette \"" + std::string(colors.asString()) + "\" does not exist");
      else d.colors = it->colors;
    } else {
      for (json::Value c : colors.items()) {
        ColorIndex ci = findColor(c.asString());
        if (ci == kNone16) fail("colour \"" + std::string(c.asString()) + "\" does not exist");
        else d.colors.push_back(ci);
      }
    }
    if (d.colors.empty()) fail("needs at least one colour");
    d.strength = int(p.integer("strength", 1));

    if (errors.size() != before) {
      ok = false;
      continue;
    }
    if (std::find(categories_.begin(), categories_.end(), d.category) == categories_.end()) categories_.push_back(d.category);
    partIds_[d.id] = PartIndex(parts_.size());
    mirrors.push_back(p.str("mirror"));
    parts_.push_back(std::move(d));
  }
  return ok;
}

}  // namespace pb
