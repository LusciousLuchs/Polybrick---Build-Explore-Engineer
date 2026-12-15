// Tests for the part library and the pb data pack (data/). Run from the repository root.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "TestMain.hpp"
#include "core/parts/PartLibrary.hpp"
#include "scene/Obj.hpp"

using namespace pb;
namespace fs = std::filesystem;

static void testDirections() {
  for (int i = 0; i < 6; ++i) {
    Dir d = static_cast<Dir>(i);
    CHECK(dirFromVector(dirVector(d)) == d);
    CHECK(opposite(opposite(d)) == d);
    CHECK((dirVector(opposite(d)) == IVec3{-dirVector(d).x, -dirVector(d).y, -dirVector(d).z}));
    for (int o = 0; o < Orientation::kCount; ++o) {
      Orientation r = Orientation::fromIndex(o);
      CHECK(dirVector(rotate(r, d)) == r.apply(dirVector(d)));
    }
  }
  CHECK(rotate(Orientation::about(Axis::X, 2), Dir::PosY) == Dir::NegY);  // upside down
}

static void testPack() {
  PartLibrary lib;
  std::string errors;
  bool ok = lib.loadPack("data", errors);
  if (!ok) std::printf("%s", errors.c_str());
  CHECK(ok);
  CHECK(lib.partCount() == 47);  // 41 bricks, 6 boat parts
  CHECK(lib.colorCount() >= 16);
  CHECK(lib.materialCount() == 7);
  // Natural materials show their own colour and can't be painted; plastic can.
  CHECK(lib.material(lib.findMaterial("pb:abs")).paintable);
  CHECK(!lib.material(lib.findMaterial("pb:wood")).paintable);
  CHECK(lib.material(lib.findMaterial("pb:copper")).r > lib.material(lib.findMaterial("pb:copper")).b);
  CHECK(lib.findPart("pb:brick_2x4") != kNoPart);
  CHECK(lib.findPart("pb:nope") == kNoPart);
  ConnTypeIndex stud = lib.findConnectorType("pb:stud"), anti = lib.findConnectorType("pb:anti_stud");
  CHECK(stud != kNone16 && anti != kNone16);
  CHECK(lib.rule(stud, anti) && lib.rule(anti, stud) && lib.rule(stud, anti)->kind == JointKind::Rigid);
  CHECK(lib.rule(stud, stud) == nullptr);
  CHECK(lib.connectorType(stud).keepoutRadius == 3 && lib.connectorType(stud).keepoutDepth == 2);
  CHECK(!lib.categories().empty());

  // 2 x 4 brick: 8 studs on top, 8 anti-studs underneath.
  const PartDef& b24 = lib.part(lib.findPart("pb:brick_2x4"));
  CHECK((b24.bounds.size() == IVec3{20, 12, 40}));
  int studs = 0, antis = 0;
  for (const ConnectorDef& c : b24.connectors) (c.type == stud ? studs : antis)++;
  CHECK(studs == 8 && antis == 8);
  CHECK(b24.mirror == lib.findPart("pb:brick_2x4"));

  // Tiles have no studs; slopes keep studs only on their back rows.
  const PartDef& tile = lib.part(lib.findPart("pb:tile_2x2"));
  for (const ConnectorDef& c : tile.connectors) CHECK(c.type == anti);
  const PartDef& slope = lib.part(lib.findPart("pb:slope_2x3"));  // 2 sloped rows of 3
  studs = 0;
  for (const ConnectorDef& c : slope.connectors)
    if (c.type == stud) {
      ++studs;
      CHECK(c.pos.z == 5);  // the one stud row is at the back (-Z side)
    }
  CHECK(studs == 2);

  std::set<std::string> ids;
  for (std::size_t i = 0; i < lib.partCount(); ++i) {
    const PartDef& p = lib.part(PartIndex(i));
    CHECK(ids.insert(p.id).second);
    if (p.category == "Boat") continue;  // testBoatParts
    const IVec3 size = p.bounds.size();
    CHECK(size.x % kTicksPerStud == 0 && size.z % kTicksPerStud == 0 && size.y % kTicksPerPlate == 0);

    // Every stud is on the top face at a stud centre; every stud position has an anti-stud underneath.
    std::set<std::pair<std::int64_t, std::int64_t>> under;
    for (const ConnectorDef& c : p.connectors) {
      CHECK(c.pos.x % 10 == 5 && c.pos.z % 10 == 5);
      if (c.type == stud) CHECK(c.pos.y == size.y && c.dir == Dir::PosY);
      if (c.type == anti) {
        CHECK(c.pos.y == 0 && c.dir == Dir::NegY);
        under.insert({c.pos.x, c.pos.z});
      }
    }
    CHECK(std::int64_t(under.size()) == (size.x / 10) * (size.z / 10));

    // The mesh exists and has the size the data says: footprint minus 0.1 mm clearance a side, height plus studs.
    for (const std::string& path : {p.mesh, p.meshFar}) {
      foundry::scene::ObjMesh m;
      std::string err;
      bool loaded = foundry::scene::loadObj(path, m, err);
      CHECK(loaded);
      if (!loaded) {
        std::printf("  %s: %s\n", path.c_str(), err.c_str());
        continue;
      }
      const double tick = kToyTickMm / 1000.0, gap = 0.0001;
      double w = m.hi[0] - m.lo[0], h = m.hi[1] - m.lo[1], d = m.hi[2] - m.lo[2];
      CHECK(std::fabs(w - (size.x * tick - 2 * gap)) < 1e-5);
      CHECK(std::fabs(d - (size.z * tick - 2 * gap)) < 1e-5);
      CHECK(std::fabs(m.lo[1]) < 1e-6);
      CHECK(h >= size.y * tick - 1e-5);  // studs and logos stick up above the body
      CHECK(std::fabs(m.lo[0] + m.hi[0]) < 1e-5 && std::fabs(m.lo[2] + m.hi[2]) < 1e-5);  // centred footprint
    }
  }
}

// The boat parts (art/boat): meshes and layers load, sit inside the part's size and are centred on its footprint;
// each has the connector it plugs in with, and the working ones say what they do.
static void testBoatParts() {
  PartLibrary lib;
  std::string errors;
  CHECK(lib.loadPack("data", errors));
  const ConnTypeIndex anti = lib.findConnectorType("pb:anti_stud");
  const MaterialIndex wood = lib.findMaterial("pb:wood");
  int boat = 0;
  for (const PartDef& p : lib.parts()) {
    if (p.category != "Boat") continue;
    ++boat;
    CHECK(!p.description.empty());
    CHECK(p.materials.size() == 1 && p.materials[0] == wood);
    bool plugs = false;
    for (const ConnectorDef& c : p.connectors) plugs |= c.type == anti && c.dir == Dir::NegY;
    CHECK(plugs);
    const IVec3 size = p.bounds.size();
    const double tick = kToyTickMm / 1000.0;
    std::vector<std::string> meshes{p.mesh};
    for (const MeshLayer& l : p.layers) {
      meshes.push_back(l.mesh);
      CHECK(l.when < int(p.states.size()));
    }
    for (const std::string& path : meshes) {
      foundry::scene::ObjMesh m;
      std::string err;
      const bool loaded = foundry::scene::loadObj(path, m, err);
      CHECK(loaded);
      if (!loaded) {
        std::printf("  %s: %s\n", path.c_str(), err.c_str());
        continue;
      }
      // Inside the part's size (a stud may stand on top), measured from the footprint's centre.
      CHECK(m.lo[0] >= -size.x * tick / 2 - 1e-5 && m.hi[0] <= size.x * tick / 2 + 1e-5);
      CHECK(m.lo[2] >= -size.z * tick / 2 - 1e-5 && m.hi[2] <= size.z * tick / 2 + 1e-5);
      CHECK(m.lo[1] >= -1e-5 && m.hi[1] <= (size.y + 3) * tick);
    }
  }
  CHECK(boat == 6);
  auto fn = [&](const char* id) { return lib.part(lib.findPart(id)).function; };
  CHECK(fn("pb:rudder").kind == "rudder" && fn("pb:rudder").area > 0);
  CHECK(fn("pb:oar").kind == "oar" && fn("pb:oar").b.x > fn("pb:oar").a.x && fn("pb:oar").b.y < fn("pb:oar").a.y);
  CHECK(fn("pb:sail").kind == "sail" && fn("pb:sail_large").area > fn("pb:sail").area * 2);
  CHECK(fn("pb:anchor").kind == "anchor" && fn("pb:anchor").length >= 20);
  CHECK(fn("pb:mast").kind.empty());
  // A sail is furled until it's set: two states, the cloth showing in one and the roll in the other.
  const PartDef& sail = lib.part(lib.findPart("pb:sail"));
  CHECK((sail.states == std::vector<std::string>{"furled", "set"}));
  int set = 0, furled = 0;
  for (const MeshLayer& l : sail.layers) (l.when == 1 ? set : l.when == 0 ? furled : set) += l.when >= 0;
  CHECK(set == 1 && furled == 2);
}

// Writes a small data pack with one broken thing in it and checks the error names the problem.
static void expectError(const char* label, const std::string& partsJson, const std::string& expected) {
  fs::path dir = fs::temp_directory_path() / ("pb_parts_test_" + std::string(label));
  fs::remove_all(dir);
  fs::create_directories(dir / "parts");
  fs::copy_file("data/connectors.json", dir / "connectors.json");
  fs::copy_file("data/materials.json", dir / "materials.json");
  fs::copy_file("data/colors.json", dir / "colors.json");
  std::ofstream(dir / "parts" / "test.json") << partsJson;
  PartLibrary lib;
  std::string errors;
  bool ok = lib.loadPack(dir.generic_string(), errors);
  CHECK(!ok);
  bool found = errors.find(expected) != std::string::npos;
  CHECK(found);
  if (!found) std::printf("  [%s] expected \"%s\" in:\n%s", label, expected.c_str(), errors.c_str());
  fs::remove_all(dir);
}

static std::string part(const std::string& fields) {
  return R"({"format":"polybrick.parts","version":1,"parts":[{"id":"t:p","size":[10,4,10],"solids":[[0,0,0,10,4,10]],)"
         R"("mesh":"m.obj","mass_g":1,"materials":["pb:abs"],"colors":"pb:standard",)" +
         fields + "}]}";
}

static void testBrokenPacks() {
  expectError("syntax", "{ \"format\": ", "test.json");
  expectError("version", R"({"format":"polybrick.parts","version":7,"parts":[]})", "unsupported version");
  expectError("conntype", part(R"("connectors":[{"type":"pb:warp","pos":[5,4,5],"dir":"+y"}])"), "\"pb:warp\" does not exist");
  expectError("connpos", part(R"("connectors":[{"type":"pb:stud","pos":[5,40,5],"dir":"+y"}])"), "outside the part");
  expectError("conndir", part(R"("connectors":[{"type":"pb:stud","pos":[5,4,5],"dir":"up"}])"), "dir must be one of");
  expectError("mirror", part(R"("mirror":"t:gone")"), "mirror part \"t:gone\" does not exist");
  expectError("color", part(R"("connectors":[], "tags":[]}, {"id":"t:q","size":[10,4,10],"solids":[[0,0,0,10,4,10]],"mesh":"m.obj","mass_g":1,"materials":["pb:abs"],"colors":["pb:plaid"])"),
              "colour \"pb:plaid\" does not exist");
  expectError("solid", R"({"format":"polybrick.parts","version":1,"parts":[{"id":"t:p","size":[10,4,10],"solids":[[0,0,0,20,4,10]],"mesh":"m.obj","mass_g":1,"materials":["pb:abs"],"colors":"pb:standard"}]})",
              "sticks out");
  expectError("namespace", R"({"format":"polybrick.parts","version":1,"parts":[{"id":"plain","size":[10,4,10],"solids":[[0,0,0,10,4,10]],"mesh":"m.obj","mass_g":1,"materials":["pb:abs"],"colors":"pb:standard"}]})",
              "namespaced");
}

int main() {
  testDirections();
  testPack();
  testBoatParts();
  testBrokenPacks();
  return testResult();
}
