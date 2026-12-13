// Tests for the network layer: wire format, server authority, and several clients staying in step.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <random>

#include "TestMain.hpp"
#include "net/Session.hpp"

using namespace pb;
using namespace pb::net;

static PartLibrary g_lib;
static PartIndex P(const char* id) { return g_lib.findPart(id); }

static void testWire() {
  std::vector<Command> cmds;
  cmds.push_back(PlaceParts{{{7, P("pb:brick_2x4"), 0, {-30, 12, 1000000}, Orientation::fromIndex(17), 3, 1, 0}}, false});
  cmds.push_back(RemoveParts{{1, 2, 300000}});
  cmds.push_back(PaintParts{{5}, {9}});
  cmds.push_back(MoveParts{{{5, P("pb:tile_1x1"), 0, {0, -8, 0}, {}, 0, 0, 0}}, true});
  Writer w;
  writeCommands(w, cmds);
  Reader r(w.bytes());
  std::vector<Command> back;
  CHECK(readCommands(r, g_lib, back) && r.done());
  CHECK(back.size() == 4);
  CHECK(std::get<PlaceParts>(back[0]).parts == std::get<PlaceParts>(cmds[0]).parts);
  CHECK(!std::get<PlaceParts>(back[0]).requireConnection);
  CHECK(std::get<RemoveParts>(back[1]).ids == std::get<RemoveParts>(cmds[1]).ids);
  CHECK(std::get<PaintParts>(back[2]).colors[0] == 9);
  CHECK(std::get<MoveParts>(back[3]).to[0].pos.y == -8);

  // Every truncation of a valid message is refused, never misread.
  for (std::size_t n = 0; n < w.bytes().size(); ++n) {
    Bytes cut(w.bytes().begin(), w.bytes().begin() + std::ptrdiff_t(n));
    Reader rc(cut);
    std::vector<Command> junk;
    CHECK(!readCommands(rc, g_lib, junk));
  }
  // Out-of-range data is refused: an unknown part index.
  Writer bad;
  bad.varint(1);
  bad.u8(1);
  bad.u8(1);
  bad.varint(1);
  bad.varint(1);
  bad.varint(99999);
  Reader rb(bad.bytes());
  std::vector<Command> junk;
  CHECK(!readCommands(rb, g_lib, junk));
}

static void testLocalSession() {
  LocalSession s(g_lib);
  Client& c = s.client();
  CHECK(c.joined());
  History h;
  std::string err;
  CHECK(h.run(c, {PlaceParts{{{0, P("pb:brick_2x4"), 0, {0, 0, 0}, {}, 0, 0, 0}}}}, &err));
  CHECK(c.scene().partCount() == 1 && s.server().scene().partCount() == 1);
  CHECK(c.scene().parts()[0].id != 0);  // the server gave it an id
  CHECK(!h.run(c, {PlaceParts{{{0, P("pb:brick_2x4"), 0, {500, 90, 0}, {}, 0, 0, 0}}}}, &err));
  CHECK(err == "not connected to anything");
  CHECK(h.undo(c));
  CHECK(c.scene().partCount() == 0 && s.server().scene().partCount() == 0);
  CHECK(h.redo(c));
  CHECK(c.scene().stateHash() == s.server().scene().stateHash());
}

static void testTwoClients() {
  Server server(g_lib);
  // Someone built before the others joined.
  execute(server.scene(), PlaceParts{{{0, P("pb:plate_8x8"), 0, {0, 0, 0}, {}, 2, 0, 0}}});
  LoopbackPair l1 = makeLoopback(), l2 = makeLoopback();
  server.addConnection(std::move(l1.a));
  server.addConnection(std::move(l2.a));
  Client a(g_lib, std::move(l1.b), "a"), b(g_lib, std::move(l2.b), "b");
  auto pump = [&] {
    server.poll();
    a.poll();
    b.poll();
  };
  a.setPump(pump);
  b.setPump(pump);
  a.join();
  b.join();
  pump();
  pump();
  CHECK(a.joined() && b.joined() && a.id() != b.id());
  CHECK(a.scene().stateHash() == server.scene().stateHash());
  CHECK(b.scene().partCount() == 1);

  // Both build at random; everyone ends up with the server's construction.
  std::mt19937 rng(7);
  History ha, hb;
  for (int i = 0; i < 200; ++i) {
    Client& c = (i % 2) ? a : b;
    History& h = (i % 2) ? ha : hb;
    const Scene& view = c.scene();
    int what = view.partCount() < 3 ? 0 : int(rng() % 4);
    std::string err;
    if (what <= 1) {
      PartInstance p{0, PartIndex(rng() % g_lib.partCount()), 0, {10 * int(rng() % 8), 4, 10 * int(rng() % 8)}, {}, ColorIndex(rng() % 8), 0, 0};
      h.run(c, {PlaceParts{{p}}}, &err);
    } else if (what == 2) {
      h.run(c, {RemoveParts{{view.parts()[rng() % view.partCount()].id}}}, &err);
    } else {
      h.undo(c, &err);  // may be refused if the other player changed those parts
    }
    pump();
  }
  CHECK(a.scene().stateHash() == server.scene().stateHash());
  CHECK(b.scene().stateHash() == server.scene().stateHash());
  CHECK(a.lastError().empty() && b.lastError().empty());

  // A client with a different part library (a renamed part: a mod, or another game version) is refused.
  namespace fs = std::filesystem;
  fs::path dir = fs::temp_directory_path() / "pb_net_test_pack";
  fs::remove_all(dir);
  fs::create_directories(dir);
  fs::copy("data", dir, fs::copy_options::recursive);
  {
    std::ifstream in(dir / "parts" / "pb_bricks.json");
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    for (std::size_t at; (at = text.find("\"pb:brick_1x1\"")) != std::string::npos;) text.replace(at, 14, "\"pb:brick_1x1b\"");
    std::ofstream(dir / "parts" / "pb_bricks.json") << text;
  }
  PartLibrary other;
  std::string errors;
  CHECK(other.loadPack(dir.generic_string(), errors));
  LoopbackPair l3 = makeLoopback();
  server.addConnection(std::move(l3.a));
  Client c(other, std::move(l3.b), "c");
  c.join();
  server.poll();
  c.poll();
  CHECK(!c.joined());
  CHECK(c.lastError().find("different part library") != std::string::npos);
  fs::remove_all(dir);
}

int main() {
  std::string errors;
  if (!g_lib.loadPack("data", errors)) {
    std::printf("%s", errors.c_str());
    return 1;
  }
  testWire();
  testLocalSession();
  testTwoClients();
  return testResult();
}
