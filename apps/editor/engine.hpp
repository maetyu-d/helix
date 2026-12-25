#pragma once
#include <QObject>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "helix/sc/player.hpp"

namespace helix::editor {

struct Breakpoint {
  bool enabled = true;
  std::optional<Coordinate> at;
  std::optional<uint32_t> walker;
  std::string condition;  // empty means always, lets are written out
};

struct PathStep { uint32_t walker = 0; Coordinate from, to; uint64_t sequence = 0; };

// The latest view of the simulation. Obsolete states are replaced, never queued.
struct UiState {
  ProgramPtr program;
  std::shared_ptr<const MachineState> machine;
  sc::Player::State transport = sc::Player::State::Stopped;
  bool broke = false;
  bool connected = false;
  std::string server;
  size_t voices = 0;
  uint64_t sentTick = 0, audibleTick = 0, late = 0;
  std::optional<uint32_t> nextWalker;  // walker about to fetch
  uint64_t programSerial = 0;          // which reset this state belongs to
};

// Records that must not be lost. Batches accumulate until the UI takes them.
struct Activity { std::vector<PathStep> path; std::vector<std::string> lines; };

struct LiveCell { int32_t x, y; std::string text; };

// Owns the machine, the player and the socket on one worker thread.
class Engine : public QObject {
  Q_OBJECT
 public:
  explicit Engine(ProgramPtr program, QObject* parent = nullptr);
  ~Engine() override;

  void reset(ProgramPtr program, uint64_t serial);
  void play();
  void pause();
  void stepInstruction();
  void stepTimestamp();
  void edit(std::vector<LiveCell> cells);
  void setBreakpoints(std::vector<Breakpoint> all);
  void connectServer(uint16_t port, std::filesystem::path documentDirectory);
  void connectServer(std::unique_ptr<sc::Transport> transport, std::filesystem::path documentDirectory);
  void disconnectServer();
  void requestExport(std::function<void(std::string, std::vector<Diagnostic>)> done);  // done runs on the UI thread

  UiState state() const;
  Activity takeActivity();

 Q_SIGNALS:
  void updated();
  void message(const QString& text);
  void resultReady();  // internal, wakes deliver() on the UI thread

 private:
  using Task = std::function<void(sc::Player&)>;
  void post(Task t);
  void run(ProgramPtr program);
  void collect(sc::Player& p);
  void publish(sc::Player& p);
  void attach(sc::Player& p, std::unique_ptr<sc::Transport> transport, const std::filesystem::path& directory);
  void applyBreakpoints(sc::Player& p);
  void deliver();
  void note(std::string line);

  sc::SystemClock clock_;
  mutable std::mutex mutex_;
  std::deque<Task> tasks_;
  std::deque<std::function<void()>> results_;
  UiState latest_;
  Activity activity_;
  bool notified_ = false, quit_ = false;
  // Worker-thread data.
  std::vector<Breakpoint> breakpoints_;
  uint64_t serial_ = 0;
  std::thread thread_;
};

}  // namespace helix::editor
