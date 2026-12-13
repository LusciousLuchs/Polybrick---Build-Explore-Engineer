#include "net/Session.hpp"

#include "core/blueprint/Blueprint.hpp"

namespace pb::net {

namespace {

enum Msg : std::uint8_t { kHello = 1, kWelcome = 2, kReject = 3, kSubmit = 4, kResult = 5, kApplied = 6, kResync = 7 };

class LoopEnd : public Transport {
 public:
  LoopEnd(std::shared_ptr<std::deque<Bytes>> in, std::shared_ptr<std::deque<Bytes>> out) : in_(std::move(in)), out_(std::move(out)) {}
  void send(Bytes msg) override { out_->push_back(std::move(msg)); }
  bool receive(Bytes& msg) override {
    if (in_->empty()) return false;
    msg = std::move(in_->front());
    in_->pop_front();
    return true;
  }

 private:
  std::shared_ptr<std::deque<Bytes>> in_, out_;
};

// The whole scene as blueprint text plus the id counter: what a joining client starts from.
void writeSnapshot(Writer& w, const Scene& s) {
  w.str(writeBlueprint(blueprintFromScene(s, {}, {}), s.library()));
  w.varint(s.nextId());
  w.u64(s.stateHash());
}

bool readSnapshot(Reader& r, Scene& s, std::string& error) {
  std::string text;
  std::uint64_t next, hash;
  if (!r.str(text) || !r.varint(next) || !r.u64(hash)) return false;
  Blueprint bp;
  if (!readBlueprint(text, s.library(), bp, error)) return false;
  s.clear();
  if (!bp.parts.empty() && !execute(s, PlaceParts{bp.parts, false}).ok) {
    error = "the server's scene doesn't load here";
    return false;
  }
  s.setNextId(PartId(next));
  s.takeEvents();
  if (s.stateHash() != hash) {
    error = "the server's scene loaded differently here";
    return false;
  }
  return true;
}

}  // namespace

LoopbackPair makeLoopback() {
  auto ab = std::make_shared<std::deque<Bytes>>(), ba = std::make_shared<std::deque<Bytes>>();
  return {std::make_unique<LoopEnd>(ba, ab), std::make_unique<LoopEnd>(ab, ba)};
}

// ---- Server ------------------------------------------------------------------------------------------------------

void Server::addConnection(std::unique_ptr<Transport> t) {
  Peer p;
  p.link = std::move(t);
  p.id = nextClient_++;
  clients_.push_back(std::move(p));
}

int Server::poll() {
  int handled = 0;
  for (std::size_t i = 0; i < clients_.size(); ++i) {
    Bytes msg;
    while (clients_[i].link->receive(msg)) {
      handle(clients_[i], msg);
      ++handled;
    }
  }
  return handled;
}

void Server::broadcast(const Bytes& msg, const Peer* except) {
  for (Peer& p : clients_)
    if (p.joined && &p != except) p.link->send(msg);
}

void Server::handle(Peer& p, const Bytes& msg) {
  Reader r(msg);
  std::uint8_t type;
  if (!r.u8(type)) return;
  if (type == kHello) {
    std::uint64_t version, fingerprint;
    std::string name;
    Writer w;
    if (!r.varint(version) || !r.u64(fingerprint) || !r.str(name)) return;
    if (version != kProtocolVersion || fingerprint != libraryFingerprint(scene_.library())) {
      w.u8(kReject);
      w.str(version != kProtocolVersion ? "different game version" : "different part library (mods or game version)");
      p.link->send(std::move(w.bytes()));
      return;
    }
    p.joined = true;
    p.name = name.substr(0, 64);
    w.u8(kWelcome);
    w.varint(p.id);
    writeSnapshot(w, scene_);
    p.link->send(std::move(w.bytes()));
    return;
  }
  if (!p.joined) return;
  if (type == kResync) {
    Writer w;
    w.u8(kWelcome);
    w.varint(p.id);
    writeSnapshot(w, scene_);
    p.link->send(std::move(w.bytes()));
    return;
  }
  if (type == kSubmit) {
    std::uint64_t request;
    std::vector<Command> cmds, inverses;
    Writer w;
    w.u8(kResult);
    if (!r.varint(request) || !readCommands(r, scene_.library(), cmds) || !r.done()) {
      w.varint(request);
      w.u8(0);
      w.str("malformed request");
      p.link->send(std::move(w.bytes()));
      return;
    }
    std::string error;
    scene_.takeEvents();
    bool ok = runTransaction(scene_, cmds, inverses, &error);
    w.varint(request);
    w.u8(ok);
    w.str(error);
    if (ok) {
      writeCommands(w, cmds);
      writeCommands(w, inverses);
      w.u64(scene_.stateHash());
      Writer b;
      b.u8(kApplied);
      b.varint(p.id);
      writeCommands(b, cmds);
      b.u64(scene_.stateHash());
      broadcast(b.bytes(), &p);
    }
    p.link->send(std::move(w.bytes()));
  }
}

// ---- Client ------------------------------------------------------------------------------------------------------

Client::Client(const PartLibrary& lib, std::unique_ptr<Transport> link, std::string name)
    : lib_(&lib), scene_(lib), link_(std::move(link)), name_(std::move(name)) {}

void Client::join() {
  Writer w;
  w.u8(kHello);
  w.varint(kProtocolVersion);
  w.u64(libraryFingerprint(*lib_));
  w.str(name_);
  link_->send(std::move(w.bytes()));
}

int Client::poll() {
  int handled = 0;
  Bytes msg;
  while (link_->receive(msg)) {
    handle(msg);
    ++handled;
  }
  return handled;
}

void Client::handle(const Bytes& msg) {
  Reader r(msg);
  std::uint8_t type;
  if (!r.u8(type)) return;
  auto applyAndCheck = [&](const std::vector<Command>& cmds, std::uint64_t hash) {
    for (const Command& c : cmds)
      if (!execute(scene_, c).ok) break;
    if (scene_.stateHash() != hash) {  // out of step with the server: ask for a fresh copy
      error_ = "resynchronising with the server";
      Writer w;
      w.u8(kResync);
      link_->send(std::move(w.bytes()));
    }
  };
  switch (type) {
    case kWelcome: {
      std::uint64_t id;
      if (!r.varint(id)) return;
      std::string err;
      if (!readSnapshot(r, scene_, err)) {
        error_ = err.empty() ? "bad welcome from the server" : err;
        return;
      }
      id_ = std::uint32_t(id);
      joined_ = true;
      error_.clear();
      return;
    }
    case kReject: {
      std::string why;
      r.str(why);
      error_ = "server refused: " + why;
      return;
    }
    case kApplied: {
      std::uint64_t from, hash;
      std::vector<Command> cmds;
      if (!r.varint(from) || !readCommands(r, *lib_, cmds) || !r.u64(hash)) return;
      applyAndCheck(cmds, hash);
      return;
    }
    case kResult: {
      std::uint64_t request, hash = 0;
      std::uint8_t ok;
      std::string err;
      if (!r.varint(request) || !r.u8(ok) || !r.str(err)) return;
      std::vector<Command> applied, inverse;
      if (ok && (!readCommands(r, *lib_, applied) || !readCommands(r, *lib_, inverse) || !r.u64(hash))) return;
      if (ok) applyAndCheck(applied, hash);
      if (request == waitingFor_) {
        answered_ = true;
        answerOk_ = ok;
        answerError_ = err;
        answerApplied_ = std::move(applied);
        answerInverse_ = std::move(inverse);
      }
      return;
    }
    default:
      return;
  }
}

bool Client::submit(std::vector<Command>& cmds, std::vector<Command>& inverses, std::string* error) {
  if (!joined_) {
    if (error) *error = "not connected";
    return false;
  }
  Writer w;
  w.u8(kSubmit);
  waitingFor_ = nextRequest_++;
  w.varint(waitingFor_);
  writeCommands(w, cmds);
  answered_ = false;
  link_->send(std::move(w.bytes()));
  for (int tries = 0; tries < 1000 && !answered_; ++tries) {
    if (pump_) pump_();
    poll();
  }
  waitingFor_ = 0;
  if (!answered_) {
    if (error) *error = "the server didn't answer";
    return false;
  }
  if (!answerOk_) {
    if (error) *error = answerError_;
    return false;
  }
  cmds = std::move(answerApplied_);
  inverses = std::move(answerInverse_);
  return true;
}

// ---- LocalSession ------------------------------------------------------------------------------------------------

LocalSession::LocalSession(const PartLibrary& lib, std::string playerName) : server_(lib) {
  LoopbackPair link = makeLoopback();
  server_.addConnection(std::move(link.a));
  client_ = std::make_unique<Client>(lib, std::move(link.b), std::move(playerName));
  client_->setPump([this] { server_.poll(); });
  client_->join();
  server_.poll();
  client_->poll();
}

}  // namespace pb::net
