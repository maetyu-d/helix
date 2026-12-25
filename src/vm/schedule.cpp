#include <algorithm>
#include <tuple>

#include "execution.hpp"

namespace helix {

// ---- Ending walkers ----------------------------------------------------------------------

void Machine::endWalker(Walker& w, Status status, std::vector<Event>& out, bool dispose) {
  std::vector<HeldVoice> closing = std::move(w.held);
  w.held.clear();
  if (dispose) {
    for (auto it = s_.releases.begin(); it != s_.releases.end();) {
      if (it->second.walker == w.id) {
        closing.push_back({it->first.second, it->second.instrument});
        it = s_.releases.erase(it);
      } else {
        ++it;
      }
    }
    std::sort(closing.begin(), closing.end(), [](const HeldVoice& a, const HeldVoice& b) { return a.voice < b.voice; });
  }
  w.status = status;
  w.block = Block::None;
  w.pendingSteps = 0;
  for (auto& queue : s_.barriers) std::erase(queue, w.id);
  for (const HeldVoice& h : closing) {
    Event e;
    e.op = EventOp::Release;
    e.walker = w.id;
    e.voice = h.voice;
    e.instrument = h.instrument;
    emit(out, std::move(e));
  }
  if (dispose && w.ownsOneShots) {
    Event e;
    e.op = EventOp::StopOneShots;
    e.walker = w.id;
    emit(out, std::move(e));
    w.ownsOneShots = false;
  }
}

void Machine::faultWalker(Walker& w, RoundBuffer* buffer, const Fault& fault) {
  if (buffer != nullptr) {
    // Nothing this walker did in the round survives, including voices and reserved children.
    for (const auto& b : buffer->births)
      s_.unborn.insert(std::upper_bound(s_.unborn.begin(), s_.unborn.end(), b.walker.id), b.walker.id);
    w.held = buffer->heldAtStart;
    w.ownsOneShots = buffer->oneShotsAtStart;
    if (buffer->colourDirty) w.regionVisits = buffer->committedVisits;
    *buffer = RoundBuffer{};
  }
  ++s_.totals.faults;
  Diagnostic d{fault.code, Severity::Error, fault.message};
  d.tick = s_.tick;
  d.walker = w.id;
  d.at = Coordinate{w.x, w.y};
  if (tracing_) {
    TraceRecord r;
    r.kind = TraceRecord::Kind::Diagnostic;
    r.diagnostic = d;
    record(std::move(r));
  }
  diagnostics_.push_back(std::move(d));
  endWalker(w, Status::Faulted, buffer != nullptr ? buffer->events : s_.tickEvents, true);
}

// ---- Tick and round boundaries -----------------------------------------------------------

std::vector<uint64_t> Machine::invalidateRegions(const std::vector<ColourChange>& changes) {
  const CommittedView view(s_.grid);
  struct Charge final : CellBudget {
    explicit Charge(Machine& machine) : m(machine) {}
    void charge(uint64_t cells) override { m.charge(cells); }
    Machine& m;
  } budget(*this);
  return s_.regions.invalidate(changes, view, s_.trackRegions, &budget);
}

void Machine::beginTick(uint64_t tick) {
  s_.tick = tick;
  s_.round = 0;
  s_.cellVisits = 0;
  s_.tickEventCount = 0;
  s_.warned.clear();
  s_.collided.clear();
  for (Walker& w : s_.walkers) w.tickInstructions = 0;
  s_.phase = Phase::RoundStart;
  while (!s_.releases.empty() && s_.releases.begin()->first.first <= tick) {
    Event e;
    e.op = EventOp::Release;
    e.voice = s_.releases.begin()->first.second;
    e.walker = s_.releases.begin()->second.walker;
    e.instrument = s_.releases.begin()->second.instrument;
    s_.releases.erase(s_.releases.begin());
    emit(s_.tickEvents, std::move(e));
  }
  std::vector<ColourChange> changes;
  bool colourChanged = false;
  while (!s_.edits.empty() && s_.edits.front().tick <= tick) {
    const Edit edit = s_.edits.front();
    s_.edits.erase(s_.edits.begin());
    const uint32_t index = s_.grid.index(edit.x, edit.y);
    const uint8_t old = s_.grid[index].colour;
    if (old != edit.cell.colour) {
      colourChanged = true;
      const auto lost = invalidateRegions({{index, old, edit.cell.colour}});
      for (Walker& w : s_.walkers)
        for (uint64_t key : lost) w.regionVisits.erase(key);
    }
    s_.grid.set(index, edit.cell);
    const OperandTuple* t = this->tuple(edit.cell.operand);
    if (t != nullptr && t->usesRegionVisits()) s_.trackRegions = true;
    if (tracing_) {
      TraceRecord r;
      r.kind = TraceRecord::Kind::Edit;
      r.writes.push_back({edit.x, edit.y, spell(edit.cell)});
      r.writeCount = 1;
      record(std::move(r));
    }
  }
  if (colourChanged) {
    std::vector<uint32_t> resumed;
    retryMoves(resumed);
  }
}

void Machine::beginRound() {
  const auto collect = [&] {
    s_.runnable.clear();
    for (const Walker& w : s_.walkers)
      if (w.status == Status::Active && w.block == Block::None && w.wake <= s_.tick) s_.runnable.push_back(w.id);
  };
  s_.buffers.clear();
  s_.splits.clear();
  collect();
  if (s_.runnable.empty()) {
    publish();
    return;
  }
  if (s_.round >= kMaxRounds) throw LimitFailure{Code::LIMIT_ROUNDS, "more than 1024 rounds in one tick"};
  if (program_->collision != Collision::Pass) {
    collide();
    collect();
  }
  s_.roundStart.clear();
  for (const Walker& w : s_.walkers)
    if (w.status == Status::Active) {
      const auto [f, o] = pitch(w);
      s_.roundStart.push_back({w.id, f, o});
    }
  s_.buffers.resize(s_.runnable.size());
  for (size_t i = 0; i < s_.runnable.size(); ++i) {
    const Walker& w = *find(s_.runnable[i]);
    s_.buffers[i].heldAtStart = w.held;
    s_.buffers[i].oneShotsAtStart = w.ownsOneShots;
  }
  s_.cursor = 0;
  s_.phase = Phase::Running;
}

bool Machine::fuse(Walker& into, Walker& from) {
  if (into.stack.size() + from.stack.size() > kMaxStack) {
    faultWalker(into, nullptr, Fault{Code::STACK_OVERFLOW, "fused stack exceeds 1024 words"});
    return false;
  }
  into.stack.insert(into.stack.end(), from.stack.begin(), from.stack.end());
  endWalker(from, Status::Ended, s_.tickEvents, false);
  return true;
}

void Machine::collide() {
  std::map<uint32_t, std::vector<uint32_t>> places;
  for (uint32_t id : s_.runnable) {
    const Walker& w = *find(id);
    places[s_.grid.index(w.x, w.y)].push_back(id);
  }
  std::vector<std::pair<uint32_t, uint32_t>> pairs;
  for (const auto& [index, ids] : places)
    for (size_t i = 0; i + 1 < ids.size(); i += 2) pairs.emplace_back(ids[i], ids[i + 1]);
  std::sort(pairs.begin(), pairs.end());
  std::set<uint32_t> mutated;
  for (const auto& pair : pairs) {
    if (!s_.collided.insert(pair).second) continue;
    Walker& low = *find(pair.first);
    Walker& high = *find(pair.second);
    const uint32_t index = s_.grid.index(low.x, low.y);
    if (tracing_) {
      TraceRecord r;
      r.kind = TraceRecord::Kind::Collision;
      r.state = collisionName(program_->collision);
      r.from = r.to = {low.x, low.y};
      r.born = {pair.first, pair.second};
      record(std::move(r));
    }
    switch (program_->collision) {
      case Collision::Pass: break;
      case Collision::Bounce: std::swap(low.dir, high.dir); break;
      case Collision::Swap: std::swap(low.stack, high.stack); break;
      case Collision::Cross: {
        const auto a = pitch(low), b = pitch(high);
        setPitch(low, b.first, b.second);
        setPitch(high, a.first, a.second);
        break;
      }
      case Collision::Fuse: fuse(low, high); break;
      case Collision::Split: {
        Birth b;
        b.walker = low;
        b.walker.id = reserveWalker();
        b.walker.parent = low.id;
        b.walker.prng = seedFor(program_->seed, b.walker.id);
        b.walker.dir = (low.dir + 4) & 7;
        b.walker.visits.clear();
        b.walker.regionVisits.clear();
        b.walker.inbox.clear();
        b.walker.held.clear();
        b.walker.ownsOneShots = false;
        b.walker.tickInstructions = 0;
        b.walker.pendingSteps = 0;
        b.spawned = true;
        s_.splits.push_back(std::move(b));
        break;
      }
      case Collision::Mutate: {
        if (!mutated.insert(index).second) break;
        Cell c = s_.grid[index];
        c.value = low32(~word(c.value));
        if (cellAllowed(c)) s_.grid.set(index, c);
        else warn(low.id, {low.x, low.y}, Code::MUTATE_SKIPPED, "white and black cells hold no value to complement");
        break;
      }
    }
  }
}

// ---- Commit ------------------------------------------------------------------------------

bool Machine::commitGrid(size_t& written) {
  std::map<uint32_t, Cell> merged;
  bool anyDirty = false;
  for (const auto& b : s_.buffers) {  // ascending walker ID, the highest wins whole cells
    anyDirty = anyDirty || b.colourDirty;
    if (merged.empty()) merged = b.overlay;
    else
      for (const auto& [index, cell] : b.overlay) merged[index] = cell;
  }
  written = merged.size();
  std::vector<ColourChange> changes;
  for (const auto& [index, cell] : merged)
    if (s_.grid[index].colour != cell.colour) changes.push_back({index, s_.grid[index].colour, cell.colour});

  // Reconcile private region counts against the final grid before anything is replaced.
  if (anyDirty && s_.trackRegions) {
    std::vector<uint64_t> lostCommitted = invalidateRegions(changes);
    const auto lost = [&](uint64_t key) { return std::binary_search(lostCommitted.begin(), lostCommitted.end(), key); };
    std::set<uint32_t> reconciled;
    for (size_t i = 0; i < s_.buffers.size(); ++i) {
      RoundBuffer& b = s_.buffers[i];
      if (!b.colourDirty) continue;
      Walker& w = *find(s_.runnable[i]);
      reconciled.insert(w.id);
      Execution view(*this, w, &b);
      std::set<uint32_t> candidates;
      for (const auto& entry : b.overlay) candidates.insert(entry.first);
      for (const auto& c : changes) candidates.insert(c.index);
      std::vector<ColourChange> differences;
      for (uint32_t index : candidates) {
        const uint8_t mine = view.read(index).colour;
        const auto it = merged.find(index);
        const uint8_t final = it != merged.end() ? it->second.colour : s_.grid[index].colour;
        if (mine != final) differences.push_back({index, mine, final});
      }
      for (uint64_t key : b.regions.invalidate(differences, view, true, &view)) w.regionVisits.erase(key);
      for (const auto& [key, count] : b.committedVisits) {
        if (lost(key)) continue;
        const auto it = w.regionVisits.find(key);
        if (it == w.regionVisits.end()) w.regionVisits.emplace(key, count);
        else if (b.displaced.contains(key)) it->second += count;
      }
    }
    for (Walker& w : s_.walkers)
      if (!reconciled.contains(w.id))
        for (uint64_t key : lostCommitted) w.regionVisits.erase(key);
  } else if (!changes.empty()) {
    const auto lostCommitted = invalidateRegions(changes);
    for (Walker& w : s_.walkers)
      for (uint64_t key : lostCommitted) w.regionVisits.erase(key);
  }
  for (const auto& [index, cell] : merged) s_.grid.set(index, cell);
  return !changes.empty();
}

void Machine::applyLifecycle() {
  for (size_t i = 0; i < s_.buffers.size(); ++i) {
    const auto requests = std::move(s_.buffers[i].lifecycle);
    for (const LifecycleRequest& request : requests) {
      Walker& issuer = *find(s_.runnable[i]);
      Walker* target = find(request.target);
      if (request.merge) {
        if (issuer.status != Status::Active || target == nullptr || target->status != Status::Active)
          warn(issuer.id, {issuer.x, issuer.y}, Code::NO_TARGET, "MERGE participant is no longer alive");
        else
          fuse(issuer, *target);
        continue;
      }
      if (target != nullptr) {
        if (target->status == Status::Active) endWalker(*target, Status::Killed, s_.tickEvents, true);
        continue;
      }
      for (auto& b : s_.buffers)  // a child killed before birth never appears
        if (std::erase_if(b.births, [&](const Birth& birth) { return birth.walker.id == request.target; }) != 0)
          s_.unborn.insert(std::upper_bound(s_.unborn.begin(), s_.unborn.end(), request.target), request.target);
    }
  }
}

void Machine::deliverBirths(std::vector<uint32_t>& born) {
  std::vector<Birth> births = std::move(s_.splits);
  s_.splits.clear();
  for (auto& b : s_.buffers) {
    for (auto& birth : b.births) births.push_back(std::move(birth));
    b.births.clear();
  }
  for (Birth& birth : births) {
    const uint32_t id = birth.walker.id;
    if (birth.spawned && birth.issuer != 0 && s_.grid.at(birth.walker.x, birth.walker.y).colour == kBlack) {
      s_.unborn.insert(std::upper_bound(s_.unborn.begin(), s_.unborn.end(), id), id);
      Walker& issuer = *find(birth.issuer);
      if (issuer.status == Status::Active)
        faultWalker(issuer, nullptr, Fault{Code::BAD_BIRTH, "SPAWN target became black in this round"});
      continue;
    }
    ++s_.totals.births;
    born.push_back(id);
    s_.walkers.push_back(std::move(birth.walker));
    Walker& w = s_.walkers.back();
    Execution e(*this, w, nullptr);
    try {
      if (birth.spawned) e.place(birth.issuer != 0);
      else e.move();
    } catch (const Fault& f) {
      faultWalker(w, nullptr, f);
    }
  }
}

void Machine::deliverMessages() {
  for (size_t i = 0; i < s_.buffers.size(); ++i)
    for (int32_t message : s_.buffers[i].messages)
      for (const RoundStart& r : s_.roundStart) {
        Walker& w = *find(r.id);
        if (r.id == s_.runnable[i] || w.status != Status::Active) continue;
        if (w.inbox.size() >= kMaxInbox) faultWalker(w, nullptr, Fault{Code::INBOX_OVERFLOW, "inbox exceeds 1024 words"});
        else w.inbox.push_back(message);
      }
}

// Finishes a blocked instruction. False when the walker faulted.
bool Machine::resume(Walker& w) {
  Execution e(*this, w, nullptr);
  try {
    if (w.block == Block::Receive) {
      if (w.stack.size() >= kMaxStack) throw Fault{Code::STACK_OVERFLOW, "stack exceeds 1024 words"};
      w.stack.push_back(w.inbox.front());
      w.inbox.erase(w.inbox.begin());
    }
    w.block = Block::None;
    w.wake = std::max(w.wake, s_.tick);
    e.move();
    return true;
  } catch (const Fault& f) {
    faultWalker(w, nullptr, f);
    return false;
  }
}

void Machine::retryMoves(std::vector<uint32_t>& resumed) {
  for (Walker& w : s_.walkers)
    if (w.status == Status::Active && w.block == Block::Move && resume(w) && w.block == Block::None) resumed.push_back(w.id);
}

void Machine::wakeWaiters(std::vector<uint32_t>& resumed) {
  for (size_t i = 0; i < s_.runnable.size(); ++i) {
    const Walker& w = *find(s_.runnable[i]);
    if (w.status == Status::Active && w.block == Block::Sync) s_.barriers[w.blockArgument].push_back(w.id);
  }
  for (size_t b = 0; b < s_.barriers.size(); ++b) {
    const size_t group = program_->barriers[b].count;
    while (s_.barriers[b].size() >= group) {
      auto& queue = s_.barriers[b];
      const std::vector<uint32_t> release(queue.begin(), queue.begin() + static_cast<std::ptrdiff_t>(group));
      queue.erase(queue.begin(), queue.begin() + static_cast<std::ptrdiff_t>(group));
      for (uint32_t id : release)
        if (resume(*find(id))) resumed.push_back(id);
    }
  }
  // A resumed walker can fault while landing, which may satisfy further JOINs.
  for (bool again = true; again;) {
    again = false;
    for (Walker& w : s_.walkers) {
      if (w.status != Status::Active) continue;
      bool ready = w.block == Block::Receive && !w.inbox.empty();
      if (w.block == Block::Join) {
        const Walker* target = find(w.blockArgument);
        ready = target == nullptr || target->status != Status::Active;
      }
      if (!ready) continue;
      if (resume(w)) resumed.push_back(w.id);
      again = true;
    }
  }
}

void Machine::commit() {
  // Everything below completes before a limit is reported, so no partial commit is visible.
  deferLimits_ = true;
  struct Restore { bool& flag; ~Restore() { flag = false; } } restore{deferLimits_};
  TraceRecord r;
  r.kind = TraceRecord::Kind::Commit;
  size_t written = 0;
  std::vector<uint32_t> activeBefore;
  for (const RoundStart& start : s_.roundStart) activeBefore.push_back(start.id);
  const bool colourChanged = commitGrid(written);
  for (size_t i = 0; i < s_.buffers.size(); ++i) {
    RoundBuffer& b = s_.buffers[i];
    for (Event& e : b.events) s_.tickEvents.push_back(std::move(e));
    for (const auto& [due, v] : b.releases)
      s_.releases.emplace(std::pair{due, v.voice}, ScheduledRelease{s_.runnable[i], v.instrument});
    b.events.clear();
    b.releases.clear();
    b.overlay.clear();
  }
  applyLifecycle();
  deliverBirths(r.born);
  deliverMessages();
  if (colourChanged) retryMoves(r.resumed);
  wakeWaiters(r.resumed);
  for (uint32_t id : activeBefore)
    if (find(id)->status != Status::Active) r.ended.push_back(id);
  r.writeCount = written;
  if (tracing_ && (written != 0 || !r.born.empty() || !r.ended.empty() || !r.resumed.empty())) {
    std::sort(r.resumed.begin(), r.resumed.end());
    record(std::move(r));
  }
  s_.buffers.clear();
  s_.phase = Phase::RoundStart;
  ++s_.round;
  if (s_.cellVisits > kMaxCellVisits) throw LimitFailure{Code::LIMIT_CELLS, "more than 4194304 cell visits in one tick"};
  if (s_.tickEventCount > kMaxTickEvents) throw LimitFailure{Code::LIMIT_EVENTS, "more than 8192 logical events in one tick"};
}

void Machine::publish() {
  for (Event& e : s_.tickEvents) {
    e.sequence = s_.nextEvent++;
    ++s_.totals.events;
    if (tracing_) {
      TraceRecord r;
      r.kind = TraceRecord::Kind::Event;
      r.event = e;
      record(std::move(r));
    }
    events_.push_back(std::move(e));
  }
  s_.tickEvents.clear();
  s_.runnable.clear();
  s_.roundStart.clear();
  s_.cursor = 0;
  s_.published = s_.tick == UINT64_MAX ? s_.tick : s_.tick + 1;
  s_.phase = Phase::Between;
  // Keep recent finished walkers for inspection, but bound the total in long fork-heavy runs.
  constexpr size_t kKeepFinished = 1024;
  size_t finished = 0;
  for (const Walker& w : s_.walkers) finished += w.status != Status::Active;
  if (finished > 2 * kKeepFinished) {
    size_t excess = finished - kKeepFinished;
    std::erase_if(s_.walkers, [&](const Walker& w) {
      if (w.status == Status::Active || w.id <= program_->walkers.size() || excess == 0) return false;
      --excess;
      return true;
    });
  }
}

void Machine::haltSession(Code code, const std::string& message) {
  s_.halt = Halt::Limit;
  s_.phase = Phase::Halted;
  s_.tickEvents.clear();  // the open tick is never published
  Diagnostic d{code, Severity::Error, message};
  d.tick = s_.tick;
  if (code == Code::LIMIT_INSTRUCTIONS && s_.cursor < s_.runnable.size()) d.walker = s_.runnable[s_.cursor];
  Event cleanup;
  cleanup.op = EventOp::Cleanup;
  cleanup.tick = s_.tick;
  cleanup.sequence = s_.nextEvent++;
  if (tracing_) {
    TraceRecord r;
    r.kind = TraceRecord::Kind::Diagnostic;
    r.diagnostic = d;
    record(std::move(r));
    TraceRecord c;
    c.kind = TraceRecord::Kind::Event;
    c.event = cleanup;
    record(std::move(c));
  }
  events_.push_back(std::move(cleanup));
  diagnostics_.push_back(std::move(d));
}

void Machine::finish() {
  s_.phase = Phase::Halted;
  std::string waiting;
  for (const Walker& w : s_.walkers) {
    if (w.status != Status::Active) continue;
    if (!waiting.empty()) waiting += ", ";
    waiting += std::to_string(w.id) + " ";
    switch (w.block) {
      case Block::Join: waiting += "JOIN(" + std::to_string(w.blockArgument) + ")"; break;
      case Block::Sync: waiting += "SYNC(" + program_->barriers[w.blockArgument].name + ")"; break;
      case Block::Receive: waiting += "RECV"; break;
      default: waiting += "obstructed"; break;
    }
  }
  s_.halt = waiting.empty() ? Halt::Finished : Halt::Deadlock;
  if (waiting.empty()) return;
  Diagnostic d{Code::DEADLOCK, Severity::Error, "blocked walkers with no future work: " + waiting};
  d.tick = s_.tick;
  if (tracing_) {
    TraceRecord r;
    r.kind = TraceRecord::Kind::Diagnostic;
    r.diagnostic = d;
    record(std::move(r));
  }
  diagnostics_.push_back(std::move(d));
}

}  // namespace helix
