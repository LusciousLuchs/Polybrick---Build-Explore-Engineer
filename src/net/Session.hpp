// Client/server for shared construction. The server owns the authoritative scene: clients send transactions of
// commands, the server validates and applies them, answers the sender, and broadcasts what changed to everyone.
// Single player runs the same server in the game process, over a loopback connection.
//
// Built now: the protocol, Server, Client, and the loopback Transport. Planned (Phase 7): a network Transport
// (ENet over UDP), join and leave while running, permissions and limits, client prediction.
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/command/Commands.hpp"
#include "net/Wire.hpp"

namespace pb::net {

inline constexpr std::uint32_t kProtocolVersion = 1;

// A connection that carries whole messages in order.
class Transport {
 public:
  virtual ~Transport() = default;
  virtual void send(Bytes msg) = 0;
  virtual bool receive(Bytes& msg) = 0;  // false if nothing is waiting
  virtual bool connected() const { return true; }
};

// Two in-process ends of one connection.
struct LoopbackPair {
  std::unique_ptr<Transport> a, b;
};
LoopbackPair makeLoopback();

class Server {
 public:
  explicit Server(const PartLibrary& lib) : scene_(lib) {}
  Scene& scene() { return scene_; }
  const Scene& scene() const { return scene_; }

  void addConnection(std::unique_ptr<Transport> t);
  // Handles every waiting message. Returns the number handled.
  int poll();
  std::size_t clientCount() const { return clients_.size(); }

 private:
  struct Peer {
    std::unique_ptr<Transport> link;
    std::uint32_t id = 0;
    bool joined = false;
    std::string name;
  };
  void handle(Peer& p, const Bytes& msg);
  void broadcast(const Bytes& msg, const Peer* except);

  Scene scene_;
  std::vector<Peer> clients_;
  std::uint32_t nextClient_ = 1;
};

class Client : public Executor {
 public:
  Client(const PartLibrary& lib, std::unique_ptr<Transport> link, std::string name);

  // The client's copy of the scene, kept in step by the server.
  Scene& scene() { return scene_; }
  const Scene& scene() const { return scene_; }
  bool joined() const { return joined_; }
  std::uint32_t id() const { return id_; }
  const std::string& lastError() const { return error_; }

  // Sends Hello; the server's Welcome (with a full copy of its scene) arrives through poll().
  void join();
  // Handles every waiting message from the server.
  int poll();

  // Executor: sends a transaction and waits for the server's answer. `pump` runs between checks, so an in-process
  // server gets to handle it (a networked client would pump its socket instead).
  bool submit(std::vector<Command>& cmds, std::vector<Command>& inverses, std::string* error) override;
  void setPump(std::function<void()> pump) { pump_ = std::move(pump); }

 private:
  void handle(const Bytes& msg);

  const PartLibrary* lib_;
  Scene scene_;
  std::unique_ptr<Transport> link_;
  std::string name_;
  std::uint32_t id_ = 0;
  bool joined_ = false;
  std::string error_;
  std::function<void()> pump_;
  // The answer to the transaction in flight.
  std::uint32_t nextRequest_ = 1;
  std::uint32_t waitingFor_ = 0;
  bool answered_ = false, answerOk_ = false;
  std::string answerError_;
  std::vector<Command> answerApplied_, answerInverse_;
};

// Single player: a server and one client in this process, joined over loopback. The editor builds through
// session.client() exactly as it would through a networked client.
class LocalSession {
 public:
  explicit LocalSession(const PartLibrary& lib, std::string playerName = "Player");
  Server& server() { return server_; }
  Client& client() { return *client_; }

 private:
  Server server_;
  std::unique_ptr<Client> client_;
};

}  // namespace pb::net
