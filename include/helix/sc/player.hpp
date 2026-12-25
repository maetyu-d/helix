#pragma once
#include <deque>
#include <filesystem>
#include <memory>

#include "helix/sc/client.hpp"
#include "helix/tempo.hpp"

namespace helix::sc {

struct PlayerOptions {
  uint64_t lead = 100'000'000;        // epoch ahead of the start
  uint64_t horizon = 100'000'000;     // scheduling lookahead
  uint64_t checkpoint = 5'000'000;    // musical time between resumable snapshots
  uint64_t pollInterval = 5'000'000;
  ClientOptions client;
};

// Runs a machine against real time, with or without a server. Owned by one thread. The machine
// runs ahead of the sound by the horizon, so "sent" and "audible" positions differ.
class Player {
 public:
  enum class State : uint8_t { Stopped, Playing, Draining, Finished };

  Player(ProgramPtr program, Clock& clock, PlayerOptions options, Report report);

  // Validates assets, completes the handshake and loads every definition. Playback stays
  // impossible after any failure.
  bool attach(std::unique_ptr<Transport> transport, const std::filesystem::path& documentDirectory);
  void detach();  // graceful
  bool attached() const { return client_ != nullptr && client_->connected(); }

  bool play();
  void pause();                     // returns to the first unplayed tick
  void reset(ProgramPtr program);   // stops, a new program needs a new attach when instruments changed
  void poll();                      // call at least every pollInterval while playing
  void setBound(uint64_t exclusiveTick) { bound_ = exclusiveTick; }
  void setBreakpoint(std::function<bool(const Walker&)> f) { breakpoint_ = std::move(f); }

  bool stepInstruction();  // stopped only, silent
  bool stepTimestamp();
  std::optional<uint64_t> queueEdit(int32_t x, int32_t y, const std::string& text, Diagnostic& error);

  State state() const { return state_; }
  bool brokeOnBreakpoint() const { return broke_; }
  Machine& machine() { return machine_; }
  const Client* client() const { return client_.get(); }
  uint64_t sentTick() const { return machine_.state().published; }
  uint64_t audibleTick();           // first tick that has not sounded yet, may pass sentTick in a rest
  uint64_t late() const { return late_; }

 private:
  struct Checkpoint {
    uint64_t tick = 0;              // everything before this tick has run
    Snapshot snapshot;
    std::map<uint64_t, Event> open;
    size_t edits = 0;               // length of the edit log at that point
  };
  struct LoggedEdit { uint64_t tick; int32_t x, y; std::string text; };

  uint64_t target(uint64_t tick) const;  // steady time
  void track(const std::vector<Event>& events);
  void forwardDiagnostics();
  void schedule(uint64_t now);
  void rewind();
  void stopSound();
  void freeze();

  Clock& clock_;
  PlayerOptions options_;
  Report report_;
  Machine machine_;
  std::unique_ptr<Transport> transport_;
  std::unique_ptr<Client> client_;
  State state_ = State::Stopped;
  uint64_t bound_ = UINT64_MAX;
  std::function<bool(const Walker&)> breakpoint_;
  bool broke_ = false, bypass_ = false;
  uint64_t epochSteady_ = 0, epochSystem_ = 0, base_ = 0;  // base_ in musical nanoseconds
  uint64_t position_ = 0;           // audible tick while stopped
  uint64_t lastTarget_ = 0, late_ = 0;
  Client::Residue residue_;
  std::map<uint64_t, Event> open_;  // gated voices whose gate is still up
  std::deque<Checkpoint> checkpoints_;
  std::vector<LoggedEdit> edits_;
};

struct LiveOptions {
  uint16_t port = 57110;
  std::filesystem::path documentDirectory;
  uint64_t until = UINT64_MAX;
  std::function<bool()> interrupt;
  Report report;
};
struct LiveResult {
  bool transportOk = false, runtimeOk = false;
  uint64_t started = 0, ended = 0, late = 0;  // ended counts nodes that finished by themselves
  std::string serverVersion, reason;
};
LiveResult playLive(ProgramPtr program, const LiveOptions& options);

}  // namespace helix::sc
