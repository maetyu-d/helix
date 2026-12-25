#include <bit>
#include <type_traits>

#include "execution.hpp"

// One symmetric description of the state drives both directions, so a field cannot be written
// without also being read. All integers are little-endian and nothing native is copied.
namespace helix {
namespace {

constexpr std::string_view kMagic = "HLXSNAP1";
constexpr uint32_t kVersion = 1;
struct Corrupt { const char* what; };

struct Writer {
  static constexpr bool reading = false;
  std::string out;
  void raw(uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) out += static_cast<char>(static_cast<unsigned char>(v >> (8 * i)));
  }
};

struct Reader {
  static constexpr bool reading = true;
  std::string_view in;
  size_t at = 0;
  size_t left() const { return in.size() - at; }
  uint64_t raw(int bytes) {
    if (left() < static_cast<size_t>(bytes)) throw Corrupt{"truncated snapshot"};
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= uint64_t{static_cast<unsigned char>(in[at++])} << (8 * i);
    return v;
  }
};

template <class A, class T> void io(A& a, T& v) requires(std::is_integral_v<T> || std::is_enum_v<T>) {
  if constexpr (A::reading) {
    const uint64_t raw = a.raw(static_cast<int>(sizeof(T)));
    if constexpr (std::is_same_v<T, bool>) {
      if (raw > 1) throw Corrupt{"invalid flag"};
      v = raw != 0;
    } else if constexpr (std::is_enum_v<T>) {
      v = static_cast<T>(raw);
    } else {
      v = std::bit_cast<T>(static_cast<std::make_unsigned_t<T>>(raw));
    }
  } else {
    a.raw(static_cast<uint64_t>(v), static_cast<int>(sizeof(T)));
  }
}
template <class A> void io(A& a, double& v) {
  uint64_t bits = std::bit_cast<uint64_t>(v);
  io(a, bits);
  v = std::bit_cast<double>(bits);
}
// Every element occupies at least one byte, so a corrupt count cannot cause a large allocation.
template <class A> size_t count(A& a, size_t n) {
  auto size = static_cast<uint32_t>(n);
  io(a, size);
  if constexpr (A::reading)
    if (size > a.left()) throw Corrupt{"impossible element count"};
  return size;
}
template <class A> void io(A& a, std::string& v) {
  const size_t n = count(a, v.size());
  if constexpr (A::reading) {
    v = std::string(a.in.substr(a.at, n));
    a.at += n;
  } else {
    a.out += v;
  }
}
template <class A, class X, class Y> void io(A& a, std::pair<X, Y>& v);
template <class A> void io(A& a, Cell& c) { io(a, c.opcode); io(a, c.colour); io(a, c.flags); io(a, c.value); io(a, c.operand); }
template <class A> void io(A& a, HeldVoice& v) { io(a, v.voice); io(a, v.instrument); }
template <class A> void io(A& a, ScheduledRelease& v) { io(a, v.walker); io(a, v.instrument); }
template <class A> void io(A& a, RoundStart& v) { io(a, v.id); io(a, v.fifths); io(a, v.octaves); }
template <class A> void io(A& a, LifecycleRequest& v) { io(a, v.merge); io(a, v.target); }
template <class A> void io(A& a, Edit& v) { io(a, v.tick); io(a, v.x); io(a, v.y); io(a, v.cell); }
template <class A> void io(A& a, Event& v);
template <class A> void io(A& a, Walker& v);
template <class A> void io(A& a, Birth& v);
template <class A> void io(A& a, RoundBuffer& v);

template <class A, class T> void io(A& a, std::vector<T>& v) {
  const size_t n = count(a, v.size());
  if constexpr (A::reading) v.clear();
  for (size_t i = 0; i < n; ++i) {
    if constexpr (A::reading) v.emplace_back();
    io(a, v[i]);
  }
}
template <class A, class K, class V> void io(A& a, std::map<K, V>& v) {
  const size_t n = count(a, v.size());
  if constexpr (A::reading) {
    for (size_t i = 0; i < n; ++i) {
      std::pair<K, V> entry;
      io(a, entry.first);
      io(a, entry.second);
      if (!v.insert(std::move(entry)).second) throw Corrupt{"duplicate key"};
    }
  } else {
    for (auto& [key, value] : v) {
      K k = key;
      io(a, k);
      io(a, value);
    }
  }
}
template <class A, class K> void io(A& a, std::set<K>& v) {
  const size_t n = count(a, v.size());
  if constexpr (A::reading) {
    for (size_t i = 0; i < n; ++i) {
      K k{};
      io(a, k);
      v.insert(k);
    }
  } else {
    for (K k : v) io(a, k);
  }
}
template <class A, class X, class Y> void io(A& a, std::pair<X, Y>& v) { io(a, v.first); io(a, v.second); }

template <class A> void io(A& a, Event& v) {
  io(a, v.tick); io(a, v.sequence); io(a, v.walker); io(a, v.voice); io(a, v.op); io(a, v.instrument);
  io(a, v.fifths); io(a, v.octaves); io(a, v.root); io(a, v.suppressed); io(a, v.held); io(a, v.value);
  io(a, v.controls);
}

template <class A> void io(A& a, Walker& v) {
  io(a, v.id); io(a, v.parent); io(a, v.x); io(a, v.y); io(a, v.dir); io(a, v.mode); io(a, v.u); io(a, v.z);
  io(a, v.orientation); io(a, v.drift); io(a, v.anchor.fifths); io(a, v.anchor.octaves); io(a, v.anchor.orientation);
  io(a, v.wake); io(a, v.executed); io(a, v.eventCount); io(a, v.stack);
  for (int32_t& r : v.registers) io(a, r);
  io(a, v.prng); io(a, v.previousColour);
  std::map<uint32_t, uint32_t> visits(v.visits.begin(), v.visits.end());  // canonical order
  io(a, visits);
  if constexpr (A::reading) v.visits = {visits.begin(), visits.end()};
  io(a, v.regionVisits); io(a, v.instrument); io(a, v.banks); io(a, v.inbox); io(a, v.block);
  io(a, v.blockArgument); io(a, v.pendingSteps); io(a, v.held); io(a, v.ownsOneShots); io(a, v.status);
  io(a, v.tickInstructions);
}

template <class A> void io(A& a, Birth& v) { io(a, v.walker); io(a, v.issuer); io(a, v.spawned); }

template <class A> void io(A& a, RoundBuffer& v) {
  io(a, v.overlay); io(a, v.events); io(a, v.lifecycle); io(a, v.births); io(a, v.messages); io(a, v.releases);
  io(a, v.heldAtStart); io(a, v.oneShotsAtStart); io(a, v.colourDirty); io(a, v.committedVisits); io(a, v.displaced);
}

// Region labels are a cache, but which components are cached affects the cell budget, so the
// labelled components travel as seeds and are recomputed on load.
template <class A> void ioState(A& a, MachineState& s, const Program& p, std::vector<uint32_t>& seeds,
                                std::vector<std::vector<uint32_t>>& bufferSeeds) {
  if constexpr (A::reading) {
    const size_t cells = static_cast<size_t>(p.width) * static_cast<size_t>(p.height);
    if (a.left() < cells * 12) throw Corrupt{"truncated grid"};
    std::vector<Cell> grid(cells);
    for (Cell& c : grid) io(a, c);
    s.grid = Grid(p.width, p.height, std::move(grid));
  } else {
    for (Cell c : s.grid.cells()) io(a, c);
  }
  io(a, s.walkers); io(a, s.unborn); io(a, s.nextWalker); io(a, s.nextVoice); io(a, s.nextEvent); io(a, s.nextTrace);
  io(a, s.tick); io(a, s.published); io(a, s.round); io(a, s.phase); io(a, s.halt); io(a, s.runnable); io(a, s.cursor);
  io(a, s.buffers); io(a, bufferSeeds); io(a, s.roundStart); io(a, s.collided); io(a, s.splits); io(a, s.releases);
  io(a, s.barriers); io(a, s.tickEvents); io(a, s.cellVisits); io(a, s.tickEventCount); io(a, s.warned); io(a, s.edits);
  io(a, seeds); io(a, s.trackRegions);
  io(a, s.totals.instructions); io(a, s.totals.events); io(a, s.totals.faults); io(a, s.totals.warnings); io(a, s.totals.births);
}

void require(bool ok, const char* what) {
  if (!ok) throw Corrupt{what};
}

class Validator {
 public:
  Validator(const MachineState& s, const Program& p) : s_(s), p_(p), cells_(p.grid.size()) {}

  void run(const std::vector<uint32_t>& seeds, const std::vector<std::vector<uint32_t>>& bufferSeeds) const {
    for (const Cell& c : s_.grid.cells()) cell(c);
    uint32_t last = 0;
    for (const Walker& w : s_.walkers) {
      require(w.id > last && w.id < s_.nextWalker, "walker IDs are not ascending");
      last = w.id;
      walker(w);
    }
    require(s_.phase <= Phase::Halted && s_.halt <= Halt::Limit, "invalid phase");
    require((s_.phase == Phase::Halted) == (s_.halt != Halt::None), "phase and halt disagree");
    require(s_.cursor <= s_.runnable.size(), "invalid cursor");
    require(s_.phase != Phase::Running || s_.buffers.size() == s_.runnable.size(), "round buffers do not match walkers");
    require(bufferSeeds.size() == s_.buffers.size(), "round buffers do not match regions");
    for (uint32_t id : s_.runnable) require(alive(id), "unknown runnable walker");
    for (const RoundStart& r : s_.roundStart) require(alive(r.id), "unknown round-start walker");
    require(s_.barriers.size() == p_.barriers.size(), "barriers do not match the program");
    for (const auto& queue : s_.barriers)
      for (uint32_t id : queue) require(alive(id), "unknown barrier walker");
    for (const RoundBuffer& b : s_.buffers) {
      for (const auto& [index, c] : b.overlay) { require(index < cells_, "overlay outside the grid"); cell(c); }
      for (const Birth& birth : b.births) { walker(birth.walker); require(alive(birth.issuer), "unknown issuer"); }
      for (const Event& e : b.events) event(e);
      for (const HeldVoice& h : b.heldAtStart) require(instrument(h.instrument), "unknown voice instrument");
      for (const auto& release : b.releases) require(instrument(release.second.instrument), "unknown voice instrument");
    }
    for (const Birth& birth : s_.splits) walker(birth.walker);
    for (const Event& e : s_.tickEvents) event(e);
    for (const auto& entry : s_.releases) require(instrument(entry.second.instrument), "unknown voice instrument");
    for (const Edit& e : s_.edits) { require(s_.grid.contains(e.x, e.y), "edit outside the grid"); cell(e.cell); }
    for (uint32_t seed : seeds) require(seed < cells_, "region outside the grid");
    for (const auto& list : bufferSeeds)
      for (uint32_t seed : list) require(seed < cells_, "region outside the grid");
  }

 private:
  bool instrument(int32_t i) const { return i >= 0 && i < static_cast<int32_t>(p_.instruments.size()); }
  bool alive(uint32_t id) const {
    for (const Walker& w : s_.walkers)
      if (w.id == id) return true;
    return false;
  }
  void cell(const Cell& c) const {
    const OpInfo* info = opcodeInfo(c.opcode);
    require(info != nullptr && c.colour <= kBlack && c.flags == 0 && cellAllowed(c), "invalid cell");
    if (c.operand == 0) { require(!info->requiresOperands(), "operands are missing"); return; }
    const size_t fixed = p_.pool.size();
    require(c.operand < fixed + s_.extraPool.size(), "operand index out of range");
    const OperandTuple& t = c.operand < fixed ? p_.pool[c.operand] : *s_.extraPool[c.operand - fixed];
    require(t.opcode == c.opcode, "operands belong to another opcode");
  }
  void walker(const Walker& w) const {
    require(s_.grid.contains(w.x, w.y), "walker outside the grid");
    require(w.dir >= 0 && w.dir < 8 && w.mode <= Mode::Free, "invalid heading or mode");
    require((w.orientation == 1 || w.orientation == -1) && (w.anchor.orientation == 1 || w.anchor.orientation == -1), "invalid orientation");
    const auto bounded = [](int64_t v) { return v <= 2 * kPitchLimit && v >= -2 * kPitchLimit; };
    require(bounded(w.u) && bounded(w.z) && bounded(w.anchor.fifths) && bounded(w.anchor.octaves), "pitch out of range");
    require(w.stack.size() <= kMaxStack && w.inbox.size() <= kMaxInbox, "stack or inbox too large");
    require(w.prng != 0 && w.previousColour >= -1 && w.previousColour < 36, "invalid walker state");
    require(w.status <= Status::Faulted && w.block <= Block::Sync && w.pendingSteps <= 2, "invalid walker status");
    require(w.block != Block::Sync || w.blockArgument < p_.barriers.size(), "unknown barrier");
    require(w.instrument >= -1 && w.instrument < static_cast<int32_t>(p_.instruments.size()), "unknown instrument");
    require(w.banks.size() == p_.instruments.size(), "parameter banks do not match the program");
    for (size_t i = 0; i < w.banks.size(); ++i) require(w.banks[i].size() == p_.instruments[i].params.size(), "parameter bank size");
    for (const auto& [index, n] : w.visits) require(index < cells_ && n != 0, "visit outside the grid");
    for (const HeldVoice& h : w.held) require(instrument(h.instrument), "unknown voice instrument");
  }
  void event(const Event& e) const {
    require(e.op <= EventOp::Cleanup && e.instrument >= -1 && e.instrument < static_cast<int32_t>(p_.instruments.size()), "invalid event");
  }
  const MachineState& s_;
  const Program& p_;
  uint32_t cells_;
};

struct OverlayView final : ColourView {
  OverlayView(const Grid& g, const std::map<uint32_t, Cell>& o) : grid(g), overlay(o) {}
  uint8_t colour(uint32_t i) const override {
    const auto it = overlay.find(i);
    return it == overlay.end() ? grid[i].colour : it->second.colour;
  }
  const Grid& grid;
  const std::map<uint32_t, Cell>& overlay;
};

}  // namespace

std::string Snapshot::serialise() const {
  Writer w;
  w.out = std::string(kMagic);
  uint32_t version = kVersion;
  io(w, version);
  std::string source = program_->source;
  io(w, source);
  std::vector<std::string> pool, extra;
  for (const OperandTuple& t : program_->pool) pool.push_back(t.text);
  for (const auto& t : state_->extraPool) extra.push_back(t->text);
  io(w, pool);
  io(w, extra);
  MachineState copy = *state_;
  std::vector<uint32_t> seeds = copy.regions.labelledSeeds();
  std::vector<std::vector<uint32_t>> bufferSeeds;
  for (const RoundBuffer& b : copy.buffers) bufferSeeds.push_back(b.regions.labelledSeeds());
  ioState(w, copy, *program_, seeds, bufferSeeds);
  return std::move(w.out);
}

std::optional<Snapshot> Snapshot::deserialise(ProgramPtr program, std::string_view bytes, std::string& error) {
  try {
    if (bytes.substr(0, kMagic.size()) != kMagic) throw Corrupt{"not a HELIX snapshot"};
    Reader r{bytes, kMagic.size()};
    uint32_t version = 0;
    io(r, version);
    if (version != kVersion) throw Corrupt{"unsupported snapshot version"};
    std::string source;
    io(r, source);
    if (source != program->source) throw Corrupt{"snapshot belongs to different source"};
    std::vector<std::string> pool, extra;
    io(r, pool);
    io(r, extra);
    if (pool.size() != program->pool.size()) throw Corrupt{"operand pool does not match"};
    for (size_t i = 0; i < pool.size(); ++i)
      if (pool[i] != program->pool[i].text) throw Corrupt{"operand pool does not match"};
    auto s = std::make_shared<MachineState>();
    for (const std::string& text : extra) {
      CellCompile c = compileCell(*program, text);
      if (!c.ok || !c.tuple) throw Corrupt{"invalid operand extension"};
      s->extraPool.push_back(std::make_shared<const OperandTuple>(std::move(*c.tuple)));
    }
    std::vector<uint32_t> seeds;
    std::vector<std::vector<uint32_t>> bufferSeeds;
    ioState(r, *s, *program, seeds, bufferSeeds);
    if (r.left() != 0) throw Corrupt{"trailing bytes"};
    Validator(*s, *program).run(seeds, bufferSeeds);
    s->regions = RegionCache(program->width, program->height);
    s->regions.relabel(seeds, CommittedView(s->grid));
    for (size_t i = 0; i < s->buffers.size(); ++i) {
      s->buffers[i].regions = RegionCache(program->width, program->height);
      s->buffers[i].regions.relabel(bufferSeeds[i], OverlayView(s->grid, s->buffers[i].overlay));
    }
    return Snapshot(std::move(program), std::move(s));
  } catch (const Corrupt& c) {
    error = c.what;
    return std::nullopt;
  }
}

}  // namespace helix
