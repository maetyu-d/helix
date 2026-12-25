#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "helix/program.hpp"
#include "helix/tuning.hpp"

namespace helix {

inline constexpr size_t kMaxStack = 1024;
inline constexpr size_t kMaxInbox = 1024;
inline constexpr uint32_t kMaxTickInstructions = 4096;
inline constexpr uint32_t kMaxRounds = 1024;
inline constexpr uint64_t kMaxCellVisits = 4194304;
inline constexpr uint32_t kMaxTickEvents = 8192;

// ---- Immutable logical records -----------------------------------------------------------

enum class EventOp : uint8_t {
  Start,         // gated or one-shot voice begins
  Release,       // gate closes
  Control,       // held voice control change
  StopOneShots,  // dispose of every one-shot owned by the walker
  Debug,         // TRACE
  Cleanup        // session failure, dispose of every owned node
};
std::string_view eventOpName(EventOp op);

struct Event {
  uint64_t tick = 0, sequence = 0;
  uint32_t walker = 0;
  uint64_t voice = 0;
  EventOp op = EventOp::Start;
  int32_t instrument = -1;
  int64_t fifths = 0, octaves = 0;
  double root = 0;
  bool suppressed = false;  // frequency outside 1-20000 Hz, no server start
  bool held = false;        // started by HOLD
  int32_t value = 0;        // TRACE value
  uint64_t length = 0;      // ticks until the release when known at the start, else 0. Not in snapshots or traces
  std::vector<std::pair<std::string, uint16_t>> controls;  // sorted by logical name
};

// ---- Walkers -----------------------------------------------------------------------------

enum class Status : uint8_t { Active, Ended, Killed, Faulted };
enum class Block : uint8_t { None, Move, Receive, Join, Sync };
std::string_view statusName(Status s);
std::string_view blockName(Block b);

struct Anchor { int64_t fifths = 0, octaves = 0; int32_t orientation = 1; };
struct HeldVoice { uint64_t voice = 0; int32_t instrument = -1; };
struct ScheduledRelease { uint32_t walker = 0; int32_t instrument = -1; };

struct Walker {
  uint32_t id = 0, parent = 0;
  int32_t x = 0, y = 0;
  int32_t dir = 0;
  Mode mode = Mode::Absolute;
  int64_t u = 0, z = 0;  // fifth and octave offsets
  int32_t orientation = 1;
  bool drift = true;
  Anchor anchor;
  uint64_t wake = 0;
  uint64_t executed = 0, eventCount = 0;
  std::vector<int32_t> stack;
  std::array<int32_t, 16> registers{};
  uint32_t prng = 1;
  int32_t previousColour = -1;
  std::unordered_map<uint32_t, uint32_t> visits;  // landings per cell
  std::map<uint64_t, uint32_t> regionVisits;      // landings per region key
  int32_t instrument = -1;
  std::vector<std::vector<uint16_t>> banks;       // per instrument
  std::vector<int32_t> inbox;
  Block block = Block::None;
  uint32_t blockArgument = 0;  // JOIN target or SYNC barrier
  uint32_t pendingSteps = 0;   // outstanding unit moves
  std::vector<HeldVoice> held;
  bool ownsOneShots = false;
  Status status = Status::Active;
  uint32_t tickInstructions = 0;
};

// ---- In-flight round state ---------------------------------------------------------------

struct Birth {
  Walker walker;
  uint32_t issuer = 0;
  bool spawned = false;  // SPAWN places on a cell, otherwise pendingSteps is walked
};
struct LifecycleRequest { bool merge = false; uint32_t target = 0; };

struct RoundBuffer {
  std::map<uint32_t, Cell> overlay;
  std::vector<Event> events;
  std::vector<LifecycleRequest> lifecycle;
  std::vector<Birth> births;
  std::vector<int32_t> messages;
  std::vector<std::pair<uint64_t, HeldVoice>> releases;  // deadline and voice
  std::vector<HeldVoice> heldAtStart;
  bool oneShotsAtStart = false;
  bool colourDirty = false;
  RegionCache regions;                             // private view while colourDirty
  std::map<uint64_t, uint32_t> committedVisits;    // region counts before private colour edits
  std::set<uint64_t> displaced;                    // committed keys lost in the private view
};

struct RoundStart { uint32_t id = 0; int64_t fifths = 0, octaves = 0; };

struct Edit {
  uint64_t tick = 0;  // effective tick, assigned when queued
  int32_t x = 0, y = 0;
  Cell cell;
};

enum class Phase : uint8_t { Between, RoundStart, Running, Halted };
enum class Halt : uint8_t { None, Finished, Deadlock, Limit };
std::string_view haltName(Halt h);

struct Totals { uint64_t instructions = 0, events = 0, faults = 0, warnings = 0, births = 0; };

// Everything that determines future behaviour. Copyable by value.
struct MachineState {
  Grid grid;
  std::vector<Walker> walkers;  // ascending ID, finished walkers retained for inspection
  std::vector<uint32_t> unborn;  // reserved IDs that never came to life
  uint32_t nextWalker = 1;
  uint64_t nextVoice = 1, nextEvent = 1, nextTrace = 1;
  uint64_t tick = 0;       // current tick, or the last published one between ticks
  uint64_t published = 0;  // every tick below this has been published
  uint32_t round = 0;
  Phase phase = Phase::Between;
  Halt halt = Halt::None;
  std::vector<uint32_t> runnable;
  uint32_t cursor = 0;
  std::vector<RoundBuffer> buffers;
  std::vector<RoundStart> roundStart;
  std::set<std::pair<uint32_t, uint32_t>> collided;
  std::vector<Birth> splits;
  std::map<std::pair<uint64_t, uint64_t>, ScheduledRelease> releases;  // by (tick, voice)
  std::vector<std::vector<uint32_t>> barriers;
  std::vector<Event> tickEvents;  // current tick, unpublished
  uint64_t cellVisits = 0;
  uint32_t tickEventCount = 0;
  std::set<std::pair<uint32_t, uint16_t>> warned;
  std::vector<Edit> edits;
  std::vector<std::shared_ptr<const OperandTuple>> extraPool;
  RegionCache regions;
  bool trackRegions = false;
  Totals totals;
};

class Snapshot {
 public:
  Snapshot() = default;
  Snapshot(ProgramPtr p, std::shared_ptr<const MachineState> s) : program_(std::move(p)), state_(std::move(s)) {}
  explicit operator bool() const { return state_ != nullptr; }
  const ProgramPtr& program() const { return program_; }
  const MachineState& state() const { return *state_; }

  std::string serialise() const;  // versioned little-endian bytes
  // Rejects other versions, other sources and any out-of-range content.
  static std::optional<Snapshot> deserialise(ProgramPtr program, std::string_view bytes, std::string& error);

 private:
  ProgramPtr program_;
  std::shared_ptr<const MachineState> state_;
};

// ---- Trace -------------------------------------------------------------------------------

struct TraceWrite { int32_t x = 0, y = 0; std::string cell; };
struct TraceRecord {
  enum class Kind : uint8_t { Step, Event, Diagnostic, Collision, Commit, Edit };
  Kind kind = Kind::Step;
  uint64_t tick = 0;
  uint32_t round = 0;
  uint64_t sequence = 0;
  uint32_t walker = 0;
  Coordinate from, to;
  int32_t dir = 0;
  std::string instruction;
  int64_t fifths = 0, octaves = 0;
  uint32_t popped = 0;
  std::vector<int32_t> pushed;
  std::vector<TraceWrite> writes;  // first 64
  uint64_t writeCount = 0;
  std::string state;               // sleep, block reason, status or collision name
  uint64_t wake = 0;
  std::optional<int32_t> debug;
  std::optional<Event> event;
  std::optional<Diagnostic> diagnostic;
  std::vector<uint32_t> born, ended, resumed;
};
std::string traceJson(const TraceRecord& r, const Program& program);
std::string eventJson(const Event& e, const Program& program);
std::string diagnosticJson(const Diagnostic& d);

// ---- Machine -----------------------------------------------------------------------------

struct RunLimits {
  uint64_t maxSteps = UINT64_MAX;
  std::function<bool()> interrupt;                     // polled between instructions
  std::function<bool(const Walker&)> breakpoint;       // consulted before each fetch
};
enum class StopReason : uint8_t { Halted, Tick, Steps, Breakpoint, Interrupted };
std::string_view stopReasonName(StopReason r);

class Machine {
 public:
  explicit Machine(ProgramPtr program) { reset(std::move(program)); }
  void reset(ProgramPtr program);
  void reset() { reset(program_); }

  // Executes one instruction, running scheduling work before it. False once halted.
  bool stepInstruction();
  // Completes the current tick and publishes its events. False once halted with nothing done.
  bool stepTimestamp();
  // Runs work strictly before the tick. The bound never changes the resulting trace.
  StopReason runUntil(uint64_t exclusiveTick, const RunLimits& limits = {});

  // Runs scheduling work until a walker is about to fetch. Null at the bound or when halted.
  const Walker* prepare(uint64_t exclusiveTick = UINT64_MAX);
  std::optional<uint64_t> nextTick() const;  // tick of the next work, including the open tick

  Snapshot snapshot() const;
  bool restore(const Snapshot& s);  // false when the program differs

  std::vector<Event> drainEvents();
  std::vector<Diagnostic> drainDiagnostics();
  void setTracing(bool on) { tracing_ = on; }
  std::vector<TraceRecord> drainTrace();

  // Queues a grid edit for the next unpublished tick, at or after notBefore.
  // Returns the effective tick, or an error diagnostic.
  std::optional<uint64_t> queueEdit(int32_t x, int32_t y, std::string_view cellText, uint64_t notBefore,
                                    Diagnostic& error);

  const Program& program() const { return *program_; }
  const ProgramPtr& programPtr() const { return program_; }
  const MachineState& state() const { return s_; }
  const Walker* walker(uint32_t id) const;
  bool halted() const { return s_.halt != Halt::None; }
  const OperandTuple* tuple(uint32_t index) const;
  std::string spell(const Cell& c) const { return spellCell(c, tuple(c.operand)); }
  std::string exportSource(std::vector<Diagnostic>* warnings = nullptr) const;
  std::pair<int64_t, int64_t> pitch(const Walker& w) const;  // effective F, O
  int32_t evaluate(const ExprCode& code, const Walker& w) const;  // debugger, no side effects

 private:
  friend struct Execution;
  struct Fault { Code code; std::string message; };
  struct LimitFailure { Code code; std::string message; };

  // schedule.cpp
  void beginTick(uint64_t tick);
  void beginRound();
  void collide();
  void commit();
  void publish();
  void haltSession(Code code, const std::string& message);
  void finish();
  bool advance();  // one unit of non-instruction work, false when an instruction is due or halted
  void execute();
  bool commitGrid(size_t& written);  // true when a colour changed
  std::vector<uint64_t> invalidateRegions(const std::vector<ColourChange>& changes);
  void applyLifecycle();
  void deliverBirths(std::vector<uint32_t>& born);
  void deliverMessages();
  bool resume(Walker& w);
  void retryMoves(std::vector<uint32_t>& resumed);
  void wakeWaiters(std::vector<uint32_t>& resumed);
  bool fuse(Walker& into, Walker& from);
  void endWalker(Walker& w, Status status, std::vector<Event>& out, bool dispose);
  void faultWalker(Walker& w, RoundBuffer* buffer, const Fault& fault);
  void initialiseWalker(Walker& w, uint32_t id) const;
  bool knownWalker(uint32_t id) const;
  uint32_t reserveWalker();

  // shared services
  Walker* find(uint32_t id);
  void charge(uint64_t cells);
  void emit(std::vector<Event>& out, Event e);
  void warn(uint32_t walker, Coordinate at, Code code, std::string message);
  void record(TraceRecord r);
  void setPitch(Walker& w, int64_t fifths, int64_t octaves) const;

  ProgramPtr program_;
  MachineState s_;
  std::vector<Event> events_;
  std::vector<Diagnostic> diagnostics_;
  std::vector<TraceRecord> trace_;
  bool tracing_ = false;
  bool deferLimits_ = false;  // commits finish before a limit failure is raised
};

}  // namespace helix
