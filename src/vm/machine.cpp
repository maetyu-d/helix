#include "helix/machine.hpp"

#include <algorithm>

#include "execution.hpp"

namespace helix {

std::string_view eventOpName(EventOp op) {
  constexpr std::string_view names[] = {"start", "release", "control", "stop-oneshots", "debug", "cleanup"};
  return names[static_cast<size_t>(op)];
}
std::string_view statusName(Status s) {
  constexpr std::string_view names[] = {"active", "ended", "killed", "faulted"};
  return names[static_cast<size_t>(s)];
}
std::string_view blockName(Block b) {
  constexpr std::string_view names[] = {"", "move", "recv", "join", "sync"};
  return names[static_cast<size_t>(b)];
}
std::string_view haltName(Halt h) {
  constexpr std::string_view names[] = {"running", "finished", "deadlock", "limit"};
  return names[static_cast<size_t>(h)];
}
std::string_view stopReasonName(StopReason r) {
  constexpr std::string_view names[] = {"halted", "until", "max-steps", "breakpoint", "interrupted"};
  return names[static_cast<size_t>(r)];
}

void Machine::initialiseWalker(Walker& w, uint32_t id) const {
  w.id = id;
  w.prng = seedFor(program_->seed, id);
  w.banks.clear();
  for (const auto& i : program_->instruments) {
    std::vector<uint16_t> bank;
    for (const auto& b : i.params) bank.push_back(b.initial);
    w.banks.push_back(std::move(bank));
  }
}

void Machine::reset(ProgramPtr program) {
  program_ = std::move(program);
  s_ = MachineState{};
  events_.clear();
  diagnostics_.clear();
  trace_.clear();
  deferLimits_ = false;
  s_.grid = program_->grid;
  s_.regions = RegionCache(program_->width, program_->height);
  s_.barriers.resize(program_->barriers.size());
  // Region visit counts are only maintained once something can read them.
  s_.trackRegions = std::any_of(program_->pool.begin(), program_->pool.end(),
                                [](const OperandTuple& t) { return t.usesRegionVisits(); });
  deferLimits_ = true;  // initial placement is not charged to a tick
  for (const WalkerDecl& d : program_->walkers) {
    Walker w;
    initialiseWalker(w, s_.nextWalker++);
    w.x = d.x;
    w.y = d.y;
    w.dir = d.dir;
    w.mode = d.mode;
    w.instrument = d.instrument;
    s_.walkers.push_back(std::move(w));
    Execution(*this, s_.walkers.back(), nullptr).place(true);
  }
  s_.cellVisits = 0;
  deferLimits_ = false;
}

// ---- Services ----------------------------------------------------------------------------

Walker* Machine::find(uint32_t id) {
  const auto it = std::lower_bound(s_.walkers.begin(), s_.walkers.end(), id,
                                   [](const Walker& w, uint32_t v) { return w.id < v; });
  return it != s_.walkers.end() && it->id == id ? &*it : nullptr;
}
const Walker* Machine::walker(uint32_t id) const { return const_cast<Machine*>(this)->find(id); }

bool Machine::knownWalker(uint32_t id) const {
  if (id == 0 || id >= s_.nextWalker) return false;
  if (walker(id) != nullptr) return true;
  // Reserved in this round by another walker, so not visible yet.
  for (const auto& b : s_.buffers)
    for (const auto& birth : b.births)
      if (birth.walker.id == id) return false;
  for (const auto& birth : s_.splits)
    if (birth.walker.id == id) return false;
  return !std::binary_search(s_.unborn.begin(), s_.unborn.end(), id);
}

uint32_t Machine::reserveWalker() {
  size_t count = 1 + s_.splits.size();
  for (const auto& w : s_.walkers) count += w.status == Status::Active;
  for (const auto& b : s_.buffers) count += b.births.size();
  if (count > kMaxWalkers) throw LimitFailure{Code::LIMIT_WALKERS, "more than 128 simultaneous walkers"};
  if (s_.nextWalker == UINT32_MAX) throw LimitFailure{Code::LIMIT_WALKERS, "walker IDs are exhausted"};
  return s_.nextWalker++;
}

void Machine::charge(uint64_t cells) {
  if (!deferLimits_ && cells > kMaxCellVisits - std::min(kMaxCellVisits, s_.cellVisits))
    throw LimitFailure{Code::LIMIT_CELLS, "more than 4194304 cell visits in one tick"};
  s_.cellVisits += cells;
}

void Machine::emit(std::vector<Event>& out, Event e) {
  if (!deferLimits_ && s_.tickEventCount >= kMaxTickEvents)
    throw LimitFailure{Code::LIMIT_EVENTS, "more than 8192 logical events in one tick"};
  ++s_.tickEventCount;
  e.tick = s_.tick;
  out.push_back(std::move(e));
}

void Machine::warn(uint32_t walkerId, Coordinate at, Code code, std::string message) {
  if (!s_.warned.insert({walkerId, static_cast<uint16_t>(code)}).second) return;
  ++s_.totals.warnings;
  Diagnostic d{code, Severity::Warning, std::move(message)};
  d.tick = s_.tick;
  d.walker = walkerId;
  d.at = at;
  if (tracing_) {
    TraceRecord r;
    r.kind = TraceRecord::Kind::Diagnostic;
    r.diagnostic = d;
    record(std::move(r));
  }
  diagnostics_.push_back(std::move(d));
}

void Machine::record(TraceRecord r) {
  r.tick = s_.tick;
  r.round = s_.round;
  r.sequence = s_.nextTrace++;
  trace_.push_back(std::move(r));
}

std::pair<int64_t, int64_t> Machine::pitch(const Walker& w) const {
  if (w.mode != Mode::Absolute) return {w.u, w.z};
  return {int64_t{w.x} - program_->originX + w.u, int64_t{program_->originY} - w.y + w.z};
}

void Machine::setPitch(Walker& w, int64_t fifths, int64_t octaves) const {
  const bool absolute = w.mode == Mode::Absolute;
  w.u = absolute ? fifths - (int64_t{w.x} - program_->originX) : fifths;
  w.z = absolute ? octaves - (int64_t{program_->originY} - w.y) : octaves;
}

const OperandTuple* Machine::tuple(uint32_t index) const {
  if (index == 0) return nullptr;
  if (index < program_->pool.size()) return &program_->pool[index];
  const size_t extra = index - program_->pool.size();
  return extra < s_.extraPool.size() ? s_.extraPool[extra].get() : nullptr;
}

int32_t Machine::evaluate(const ExprCode& code, const Walker& w) const {
  auto& self = const_cast<Machine&>(*this);  // passive execution never mutates
  RoundBuffer* buffer = nullptr;
  if (s_.phase == Phase::Running && s_.cursor < s_.runnable.size() && s_.runnable[s_.cursor] == w.id)
    buffer = &self.s_.buffers[s_.cursor];
  Execution e(self, const_cast<Walker&>(w), buffer, true);
  return evalExpr(code, e);
}

std::vector<Event> Machine::drainEvents() { return std::exchange(events_, {}); }
std::vector<Diagnostic> Machine::drainDiagnostics() { return std::exchange(diagnostics_, {}); }
std::vector<TraceRecord> Machine::drainTrace() { return std::exchange(trace_, {}); }

// ---- Stepping ----------------------------------------------------------------------------

std::optional<uint64_t> Machine::nextTick() const {
  if (halted()) return std::nullopt;
  if (s_.phase != Phase::Between) return s_.tick;
  std::optional<uint64_t> next;
  const auto consider = [&](uint64_t t) { next = next ? std::min(*next, t) : t; };
  for (const Walker& w : s_.walkers)
    if (w.status == Status::Active && w.block == Block::None) consider(w.wake);
  if (!s_.releases.empty()) consider(s_.releases.begin()->first.first);
  if (!s_.edits.empty()) consider(s_.edits.front().tick);
  return next;
}

bool Machine::advance() {
  try {
    switch (s_.phase) {
      case Phase::Between:
        if (const auto next = nextTick()) {
          beginTick(*next);
          return true;
        }
        finish();
        return false;
      case Phase::RoundStart: beginRound(); return true;
      case Phase::Running:
        if (s_.cursor < s_.runnable.size()) return false;
        commit();
        return true;
      case Phase::Halted: return false;
    }
  } catch (const LimitFailure& e) {
    haltSession(e.code, e.message);
  }
  return false;
}

const Walker* Machine::prepare(uint64_t exclusiveTick) {
  while (!halted()) {
    const auto next = nextTick();
    if (next && *next >= exclusiveTick) return nullptr;
    if (!advance()) break;
  }
  return halted() ? nullptr : walker(s_.runnable[s_.cursor]);
}

bool Machine::stepInstruction() {
  if (prepare() == nullptr) return false;
  execute();
  return true;
}

bool Machine::stepTimestamp() {
  if (halted()) return false;
  if (s_.phase == Phase::Between && !advance()) return false;
  while (!halted() && s_.phase != Phase::Between)
    if (!advance() && !halted()) execute();
  return true;
}

StopReason Machine::runUntil(uint64_t exclusiveTick, const RunLimits& limits) {
  for (uint64_t steps = 0;; ++steps) {
    const Walker* w = prepare(exclusiveTick);
    if (halted()) return StopReason::Halted;
    if (w == nullptr) return StopReason::Tick;
    if (steps >= limits.maxSteps) return StopReason::Steps;
    if (limits.interrupt && limits.interrupt()) return StopReason::Interrupted;
    if (limits.breakpoint && limits.breakpoint(*w)) return StopReason::Breakpoint;
    execute();
  }
}

void Machine::execute() {
  Walker& w = *find(s_.runnable[s_.cursor]);
  RoundBuffer& buffer = s_.buffers[s_.cursor];
  Execution e(*this, w, &buffer);
  TraceRecord r;
  std::vector<int32_t> before;
  if (tracing_) {
    e.trace = &r;
    r.walker = w.id;
    r.from = {w.x, w.y};
    const Cell cell = e.read(program_->grid.index(w.x, w.y));
    r.instruction = spellInstruction(cell, tuple(cell.operand));
    before = w.stack;
  }
  try {
    if (w.tickInstructions >= kMaxTickInstructions)
      throw LimitFailure{Code::LIMIT_INSTRUCTIONS, "walker " + std::to_string(w.id) + " exceeded 4096 instructions in one tick"};
    ++w.tickInstructions;
    ++s_.totals.instructions;
    e.step();
  } catch (const Fault& f) {
    faultWalker(w, &buffer, f);
  } catch (const LimitFailure& f) {
    haltSession(f.code, f.message);
    return;
  }
  const bool yields = w.status != Status::Active || w.block != Block::None || w.wake > s_.tick;
  if (tracing_) {
    r.to = {w.x, w.y};
    r.dir = w.dir;
    std::tie(r.fifths, r.octaves) = pitch(w);
    const size_t kept = std::min(e.lowWater, w.stack.size());
    r.popped = static_cast<uint32_t>(before.size() - kept);
    r.pushed.assign(w.stack.begin() + static_cast<std::ptrdiff_t>(kept), w.stack.end());
    r.debug = e.debug;
    if (w.status != Status::Active) r.state = statusName(w.status);
    else if (w.block != Block::None) r.state = "blocked-" + std::string(blockName(w.block));
    else if (yields) r.state = "sleep";
    if (w.status == Status::Active && w.wake > s_.tick) r.wake = w.wake;
    record(std::move(r));
  }
  if (yields) ++s_.cursor;
}

// ---- Snapshots, edits and export ---------------------------------------------------------

Snapshot Machine::snapshot() const { return Snapshot(program_, std::make_shared<const MachineState>(s_)); }

bool Machine::restore(const Snapshot& s) {
  if (!s || s.program()->source != program_->source) return false;
  s_ = s.state();
  events_.clear();
  diagnostics_.clear();
  trace_.clear();
  return true;
}

std::optional<uint64_t> Machine::queueEdit(int32_t x, int32_t y, std::string_view cellText, uint64_t notBefore,
                                           Diagnostic& error) {
  if (!s_.grid.contains(x, y)) {
    error = Diagnostic{Code::OUT_OF_RANGE, Severity::Error, "edit lies outside the grid"};
    return std::nullopt;
  }
  if (s_.halt == Halt::Limit) {
    error = Diagnostic{Code::BAD_ARGUMENT, Severity::Error, "the session stopped on a limit, reset it first"};
    return std::nullopt;
  }
  CellCompile c = compileCell(*program_, cellText);
  if (!c.ok) {
    error = c.error;
    return std::nullopt;
  }
  if (c.tuple) {
    size_t slot = 0;
    while (slot < s_.extraPool.size() && s_.extraPool[slot]->text != c.tuple->text) ++slot;
    if (slot == s_.extraPool.size()) s_.extraPool.push_back(std::make_shared<const OperandTuple>(std::move(*c.tuple)));
    c.cell.operand = static_cast<uint32_t>(program_->pool.size() + slot);
  }
  Edit e;
  e.x = x;
  e.y = y;
  e.cell = c.cell;
  e.tick = std::max(notBefore, s_.phase == Phase::Between || s_.phase == Phase::Halted ? s_.published : s_.tick + 1);
  const auto at = std::upper_bound(s_.edits.begin(), s_.edits.end(), e.tick,
                                   [](uint64_t t, const Edit& other) { return t < other.tick; });
  s_.edits.insert(at, e);
  if (halted()) {  // an edit may free a blocked walker
    s_.halt = Halt::None;
    s_.phase = Phase::Between;
  }
  return e.tick;
}

std::string Machine::exportSource(std::vector<Diagnostic>* warnings) const {
  if (warnings != nullptr)
    for (const auto& d : program_->walkers)
      if (s_.grid.at(d.x, d.y).colour == kBlack)
        warnings->push_back(Diagnostic{Code::BAD_START, Severity::Warning,
                                       "walker '" + d.name + "' would start on a black cell", {}, {}, {}, Coordinate{d.x, d.y}});
  return formatProgram(*program_, s_.grid,
                       [](const void* context, uint32_t index) { return static_cast<const Machine*>(context)->tuple(index); }, this);
}

}  // namespace helix
