#include "engine.hpp"

namespace helix::editor {

Engine::Engine(ProgramPtr program, QObject* parent) : QObject(parent) {
  connect(this, &Engine::resultReady, this, &Engine::deliver, Qt::QueuedConnection);
  thread_ = std::thread([this, program] { run(program); });
}

void Engine::deliver() {
  std::deque<std::function<void()>> ready;
  {
    const std::lock_guard lock(mutex_);
    ready.swap(results_);
  }
  for (const auto& f : ready) f();
}

Engine::~Engine() {
  {
    const std::lock_guard lock(mutex_);
    quit_ = true;
  }
  clock_.wake();
  thread_.join();
}

void Engine::post(Task t) {
  {
    const std::lock_guard lock(mutex_);
    tasks_.push_back(std::move(t));
  }
  clock_.wake();
}

void Engine::note(std::string line) {
  const std::lock_guard lock(mutex_);
  activity_.lines.push_back(std::move(line));
}

UiState Engine::state() const {
  const std::lock_guard lock(mutex_);
  return latest_;
}

Activity Engine::takeActivity() {
  const std::lock_guard lock(mutex_);
  notified_ = false;
  return std::exchange(activity_, {});
}

void Engine::run(ProgramPtr program) {
  sc::Player player(std::move(program), clock_, {}, [this](const Diagnostic& d) {
    note(describe(d));
    if (d.severity == Severity::Error) Q_EMIT message(QString::fromStdString(describe(d)));
  });
  player.machine().setTracing(true);
  publish(player);
  uint64_t lastPublish = clock_.steady();
  bool dirty = false;
  bool wasAttached = false;
  std::string shownStatus;
  for (;;) {
    std::deque<Task> tasks;
    {
      const std::lock_guard lock(mutex_);
      if (quit_) break;
      tasks.swap(tasks_);
    }
    for (auto& t : tasks) t(player);
    const auto before = player.state();
    player.poll();
    using State = sc::Player::State;
    const bool moving = player.state() == State::Playing || player.state() == State::Draining;
    collect(player);
    dirty = dirty || moving || !tasks.empty() || before != player.state();
    // Status replies and a lost server also matter while the transport is stopped.
    const bool attached = player.attached();
    const std::string status = attached ? player.client()->serverStatus() : std::string();
    if (attached != wasAttached || status != shownStatus) {
      dirty = true;
      wasAttached = attached;
      shownStatus = status;
    }
    const uint64_t now = clock_.steady();
    // Tasks answer at once, running state is limited to about 60 updates a second.
    if (dirty && (!tasks.empty() || now - lastPublish > 16'000'000)) {
      publish(player);
      lastPublish = now;
      dirty = false;
    }
    clock_.wait(moving || player.client() != nullptr ? 5'000'000 : 50'000'000);
  }
  player.detach();
}

void Engine::collect(sc::Player& p) {
  auto trace = p.machine().drainTrace();
  if (trace.empty()) return;
  Activity a;
  for (const TraceRecord& r : trace) {
    if (r.kind == TraceRecord::Kind::Step) a.path.push_back({r.walker, r.from, r.to, r.sequence});
    else if (r.kind == TraceRecord::Kind::Edit) a.lines.push_back("tick " + std::to_string(r.tick) + " edit (" + std::to_string(r.writes[0].x) + "," + std::to_string(r.writes[0].y) + ") " + r.writes[0].cell);
    else if (r.kind == TraceRecord::Kind::Event) {
      const Event& e = *r.event;
      std::string line = "tick " + std::to_string(e.tick) + " walker " + std::to_string(e.walker) + " " + std::string(eventOpName(e.op));
      if (e.voice != 0) line += " voice " + std::to_string(e.voice);
      if (e.op == EventOp::Start) line += " F" + std::to_string(e.fifths) + " O" + std::to_string(e.octaves) + (e.suppressed ? " suppressed" : "");
      if (e.op == EventOp::Debug) line += " " + std::to_string(e.value);
      a.lines.push_back(std::move(line));
    }
  }
  const std::lock_guard lock(mutex_);
  activity_.path.insert(activity_.path.end(), a.path.begin(), a.path.end());
  for (auto& l : a.lines) activity_.lines.push_back(std::move(l));
}

void Engine::publish(sc::Player& p) {
  UiState s;
  s.program = p.machine().programPtr();
  s.machine = std::make_shared<const MachineState>(p.machine().state());
  s.transport = p.state();
  s.broke = p.brokeOnBreakpoint();
  s.connected = p.attached();
  if (p.client() != nullptr) {
    s.server = p.client()->serverVersion() + (p.client()->serverStatus().empty() ? "" : ", " + p.client()->serverStatus());
    s.voices = p.client()->voiceCount();
  }
  s.sentTick = p.sentTick();
  s.audibleTick = p.audibleTick();
  s.late = p.late();
  if (s.machine->phase == Phase::Running && s.machine->cursor < s.machine->runnable.size()) s.nextWalker = s.machine->runnable[s.machine->cursor];
  s.programSerial = serial_;
  bool tell = false;
  {
    const std::lock_guard lock(mutex_);
    latest_ = std::move(s);
    tell = !std::exchange(notified_, true);
  }
  if (tell) Q_EMIT updated();
}

void Engine::reset(ProgramPtr program, uint64_t serial) {
  post([this, program, serial](sc::Player& p) {
    p.reset(program);
    p.machine().setTracing(true);
    serial_ = serial;
    applyBreakpoints(p);
  });
}
void Engine::play() {
  post([](sc::Player& p) { p.play(); });
}
void Engine::pause() {
  post([](sc::Player& p) { p.pause(); });
}
void Engine::stepInstruction() {
  post([](sc::Player& p) { p.stepInstruction(); });
}
void Engine::stepTimestamp() {
  post([](sc::Player& p) { p.stepTimestamp(); });
}

void Engine::edit(std::vector<LiveCell> cells) {
  post([this, cells = std::move(cells)](sc::Player& p) {
    for (const LiveCell& c : cells) {
      Diagnostic error;
      const auto tick = p.queueEdit(c.x, c.y, c.text, error);
      note(tick ? "edit (" + std::to_string(c.x) + "," + std::to_string(c.y) + ") " + c.text + " takes effect at tick " + std::to_string(*tick) : describe(error));
    }
  });
}

void Engine::setBreakpoints(std::vector<Breakpoint> all) {
  post([this, all = std::move(all)](sc::Player& p) {
    breakpoints_ = all;
    applyBreakpoints(p);
  });
}

void Engine::applyBreakpoints(sc::Player& p) {
  struct Ready { Breakpoint b; std::optional<ExprCode> code; };
  std::vector<Ready> ready;
  for (const Breakpoint& b : breakpoints_) {
    if (!b.enabled) continue;
    Ready r{b, {}};
    if (!b.condition.empty()) {
      auto c = compileExpr(b.condition, &p.machine().program().lets);
      if (!c.result) {
        note("breakpoint condition ignored: " + c.error.message);
        continue;
      }
      r.code = std::move(c.result->code);
    }
    ready.push_back(std::move(r));
  }
  if (ready.empty()) {
    p.setBreakpoint({});
    return;
  }
  p.setBreakpoint([&p, ready](const Walker& w) {
    for (const Ready& r : ready) {
      if (r.b.at && !(*r.b.at == Coordinate{w.x, w.y})) continue;
      if (r.b.walker && *r.b.walker != w.id) continue;
      if (r.code && p.machine().evaluate(*r.code, w) == 0) continue;
      return true;
    }
    return false;
  });
}

void Engine::connectServer(uint16_t port, std::filesystem::path directory) {
  post([this, port, directory = std::move(directory)](sc::Player& p) {
    std::string error;
    auto transport = sc::openUdp(port, error);
    if (!transport) {
      Q_EMIT message(QString::fromStdString(error));
      return;
    }
    attach(p, std::move(transport), directory);
  });
}
void Engine::connectServer(std::unique_ptr<sc::Transport> transport, std::filesystem::path directory) {
  auto held = std::make_shared<std::unique_ptr<sc::Transport>>(std::move(transport));  // tasks must be copyable
  post([this, held, directory = std::move(directory)](sc::Player& p) { attach(p, std::move(*held), directory); });
}
void Engine::attach(sc::Player& p, std::unique_ptr<sc::Transport> transport, const std::filesystem::path& directory) {
  if (p.attach(std::move(transport), directory)) Q_EMIT message(QStringLiteral("Connected to ") + QString::fromStdString(p.client()->serverVersion()));
}
void Engine::disconnectServer() {
  post([this](sc::Player& p) {
    const bool had = p.client() != nullptr;
    p.detach();
    if (had) Q_EMIT message(QStringLiteral("Disconnected"));
  });
}

void Engine::requestExport(std::function<void(std::string, std::vector<Diagnostic>)> done) {
  post([this, done = std::move(done)](sc::Player& p) {
    std::vector<Diagnostic> warnings;
    std::string text = p.machine().exportSource(&warnings);
    {
      const std::lock_guard lock(mutex_);
      results_.push_back([done, text = std::move(text), warnings = std::move(warnings)] { done(text, warnings); });
    }
    Q_EMIT resultReady();
  });
}

}  // namespace helix::editor
