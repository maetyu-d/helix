#pragma once
#include <functional>
#include <map>
#include <set>

#include "helix/machine.hpp"
#include "helix/sc/transport.hpp"

namespace helix::sc {

using Report = std::function<void(const Diagnostic&)>;

struct ClientOptions {
  uint64_t operationTimeout = 3'000'000'000;
  uint64_t statusInterval = 1'000'000'000;
  uint64_t watchdog = 30'000'000'000;  // overdue releases and one-shots
  size_t maxVoices = 128;
};

// Handshake, node identity and voice ownership on a user-owned scsynth. Never quits the server,
// never clears its scheduler and never touches a node outside its own private group.
class Client {
 public:
  Client(Transport& transport, Clock& clock, ClientOptions options, Report report)
      : transport_(transport), clock_(clock), options_(options), report_(std::move(report)) {}

  bool connect();                                // status, notify, client ID
  // Sends the file's bytes. A file too large for one safe datagram is loaded by its absolute
  // path instead, which the server must then be able to read.
  bool loadDefinition(const std::string& path, const Bytes& bytes);
  bool openGroup();                              // fresh private group confirmed by sync
  bool sync();
  // Frees the group, forgets every voice and makes later replies about them foreign.
  void closeGroup();
  void disconnect();                             // after cleanup, unregisters notifications
  // Identity that must survive a lost connection: node IDs are never reused, and a group the
  // lost session left behind is freed once the server hands back the same client ID.
  struct Residue { int32_t clientId = -1, group = 0; uint32_t nextLocal = 1000; };
  Residue residue() const { return {clientId_, group_, nextLocal_}; }
  void adopt(const Residue& r) { residue_ = r; }

  // Turns one tick into one atomic bundle. False when it was not sent.
  bool submit(const Program& program, const std::vector<Event>& events, uint64_t timeTag, uint64_t targetSteady);
  // Drains replies, runs the watchdog and the liveness check. False when the server is gone.
  bool service();

  bool connected() const { return connected_; }
  int32_t clientId() const { return clientId_; }
  int32_t group() const { return group_; }
  size_t voiceCount() const { return nodes_.size() - stolen_; }
  uint64_t started() const { return started_; }
  uint64_t ended() const { return ended_; }  // own nodes the server reported finished
  const std::string& serverVersion() const { return version_; }
  const std::string& serverStatus() const { return status_; }

 private:
  struct Node {
    uint64_t voice = 0;
    uint32_t walker = 0;
    int32_t instrument = -1;
    bool gated = false, releasing = false, freed = false, persistent = false;
    uint64_t onset = 0, deadline = 0;  // steady time, deadline 0 while open
  };
  bool send(const OscMessage& m);
  bool await(const std::function<int(const OscMessage&)>& match, const char* what, const OscMessage* resend = nullptr);
  void handle(const OscMessage& m);
  int32_t allocate();
  void forceFree(int32_t node, std::vector<OscMessage>& out);
  void steal(std::vector<OscMessage>& out);
  void problem(Code code, Severity severity, std::string message);

  Transport& transport_;
  Clock& clock_;
  ClientOptions options_;
  Report report_;
  bool connected_ = false;
  int32_t clientId_ = -1, group_ = 0;
  uint32_t nextLocal_ = 1000;
  int32_t nextToken_ = 1;
  Residue residue_;
  uint64_t started_ = 0, ended_ = 0, lastPing_ = 0;
  std::optional<uint64_t> unanswered_;  // when the oldest unanswered ping was sent
  size_t stolen_ = 0;
  std::string version_, status_;
  std::map<int32_t, Node> nodes_;          // physical nodes until /n_end
  std::map<uint64_t, int32_t> voices_;     // logical voices that can still be addressed
  std::map<std::pair<uint32_t, int32_t>, int32_t> kept_;  // walker and instrument to its persistent node
};

}  // namespace helix::sc
