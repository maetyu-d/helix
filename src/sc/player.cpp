#include "helix/sc/player.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>

#include "helix/sc/synthdef.hpp"

namespace helix::sc {

Player::Player(ProgramPtr program, Clock& clock, PlayerOptions options, Report report)
    : clock_(clock), options_(options), report_(std::move(report)), machine_(std::move(program)) {}

// ---- Connection --------------------------------------------------------------------------

bool Player::attach(std::unique_ptr<Transport> transport, const std::filesystem::path& directory) {
  if (state_ == State::Playing || state_ == State::Draining) pause();
  detach();
  const auto problems = checkAssets(machine_.program(), directory);
  for (const auto& d : problems) report_(d);
  if (!problems.empty()) return false;
  transport_ = std::move(transport);
  client_ = std::make_unique<Client>(*transport_, clock_, options_.client, report_);
  client_->adopt(residue_);
  bool ok = client_->connect();
  std::set<std::string> loaded;
  for (const InstrumentDecl& i : machine_.program().instruments) {
    const auto text = assetPath(i, directory).u8string();
    const std::string path(text.begin(), text.end());
    if (!ok || !loaded.insert(path).second) continue;
    std::ifstream file(assetPath(i, directory), std::ios::binary);
    const Bytes bytes{std::istreambuf_iterator<char>(file), {}};
    ok = client_->loadDefinition(path, bytes);
  }
  ok = ok && client_->sync() && client_->openGroup();
  if (!ok) {
    residue_ = client_->residue();
    client_->disconnect();
    client_.reset();
    transport_.reset();
  }
  return ok;
}

void Player::detach() {
  if (state_ == State::Playing || state_ == State::Draining) pause();
  if (client_) {
    residue_ = client_->residue();
    if (client_->connected()) residue_.group = 0;  // freed by the disconnect
    client_->disconnect();
  }
  client_.reset();
  transport_.reset();
}

// ---- Transport control -------------------------------------------------------------------

uint64_t Player::target(uint64_t tick) const {
  const auto ns = tickToNanoseconds(tick, machine_.program().milliBpm, machine_.program().ppqn);
  if (!ns) return UINT64_MAX;
  return *ns >= base_ ? epochSteady_ + (*ns - base_) : epochSteady_;
}

bool Player::play() {
  if (state_ == State::Playing) return true;
  if (state_ == State::Draining) return false;
  if (client_) {
    if (!client_->connected()) {
      report_(Diagnostic{Code::TRANSPORT, Severity::Error, "the server is not connected"});
      return false;
    }
    // Bundles queued before a pause must expire before anything new can sound.
    const uint64_t quiet = lastTarget_ == 0 ? 0 : lastTarget_ + 10'000'000;
    for (uint64_t now = clock_.steady(); now < quiet; now = clock_.steady()) clock_.wait(std::min(options_.pollInterval, quiet - now));
    if (client_->group() == 0 && !client_->openGroup()) return false;
  }
  epochSteady_ = clock_.steady() + options_.lead;
  epochSystem_ = clock_.system() + options_.lead;
  base_ = tickToNanoseconds(position_, machine_.program().milliBpm, machine_.program().ppqn).value_or(0);
  checkpoints_.clear();
  edits_.clear();
  if (client_ && !open_.empty()) {
    // Voices that were open at the pause start again, so their envelopes restart.
    std::vector<Event> again;
    for (const auto& entry : open_) {
      again.push_back(entry.second);
      again.back().length = 0;  // part of the note has passed, the release message ends it
    }
    if (!client_->submit(machine_.program(), again, unixToOscTime(epochSystem_), epochSteady_)) return false;
    lastTarget_ = epochSteady_;
  }
  bypass_ = broke_;
  broke_ = false;
  state_ = State::Playing;
  return true;
}

void Player::stopSound() {
  if (client_) client_->closeGroup();
}

uint64_t Player::audibleTick() {
  if (state_ != State::Playing && state_ != State::Draining) return position_;
  const uint64_t now = clock_.steady();
  if (now < epochSteady_) return position_;
  return nanosecondsToTick(now - epochSteady_ + base_ + 1, machine_.program().milliBpm, machine_.program().ppqn);
}

void Player::rewind() {
  const uint64_t resume = audibleTick();
  position_ = resume;
  if (resume >= machine_.state().published || checkpoints_.empty()) return;
  auto it = checkpoints_.begin();
  for (auto next = checkpoints_.begin(); next != checkpoints_.end() && next->tick <= resume; ++next) it = next;
  machine_.drainEvents();
  machine_.restore(it->snapshot);
  broke_ = false;  // the stop position lies ahead again
  open_ = it->open;
  for (size_t i = it->edits; i < edits_.size(); ++i) {
    Diagnostic ignored;
    machine_.queueEdit(edits_[i].x, edits_[i].y, edits_[i].text, edits_[i].tick, ignored);
  }
  // Ticks that already sounded run again silently, which is exact because the machine is
  // deterministic and the edits carry their logged ticks.
  machine_.runUntil(resume);
  track(machine_.drainEvents());
  machine_.drainDiagnostics();
}

void Player::pause() {
  if (state_ == State::Stopped) return;
  if (state_ != State::Finished) rewind();
  stopSound();
  checkpoints_.clear();
  edits_.clear();
  if (state_ != State::Finished) state_ = State::Stopped;
}

void Player::freeze() {
  rewind();
  checkpoints_.clear();
  edits_.clear();
  state_ = State::Stopped;
}

void Player::reset(ProgramPtr program) {
  const bool sameInstruments = [&] {
    const auto& a = machine_.program().instruments;
    const auto& b = program->instruments;
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
      if (a[i].path != b[i].path || a[i].definition != b[i].definition) return false;
    return true;
  }();
  if (state_ != State::Stopped) pause();
  stopSound();
  if (!sameInstruments) detach();
  machine_.reset(std::move(program));
  open_.clear();
  broke_ = bypass_ = false;
  late_ = position_ = 0;
  state_ = State::Stopped;
}

// ---- Scheduling --------------------------------------------------------------------------

void Player::track(const std::vector<Event>& events) {
  for (const Event& e : events) {
    switch (e.op) {
      case EventOp::Start:
        if (machine_.program().instruments[static_cast<size_t>(e.instrument)].gated) open_[e.voice] = e;
        break;
      case EventOp::Release: open_.erase(e.voice); break;
      case EventOp::Control: {
        const auto it = open_.find(e.voice);
        if (it == open_.end()) break;
        for (const auto& [name, q] : e.controls)
          for (auto& control : it->second.controls)
            if (control.first == name) control.second = q;
        break;
      }
      case EventOp::Cleanup: open_.clear(); break;
      default: break;
    }
  }
}

void Player::forwardDiagnostics() {
  for (const auto& d : machine_.drainDiagnostics()) report_(d);
}

void Player::schedule(uint64_t now) {
  for (;;) {
    const auto next = machine_.nextTick();
    if (!next && !machine_.halted()) machine_.stepTimestamp();  // reports deadlock or completion
    if (!next || *next >= bound_) {
      forwardDiagnostics();
      state_ = State::Draining;
      return;
    }
    const uint64_t due = target(*next);
    if (due > now + options_.horizon) return;
    if (machine_.state().phase == Phase::Between &&
        (checkpoints_.empty() || due >= target(checkpoints_.back().tick) + options_.checkpoint)) {
      checkpoints_.push_back({machine_.state().published, machine_.snapshot(), open_, edits_.size()});
      while (checkpoints_.size() > 1 && target(checkpoints_[1].tick) <= now) checkpoints_.pop_front();
    }
    if (breakpoint_) {
      RunLimits limits;
      limits.breakpoint = [&](const Walker& w) { return !std::exchange(bypass_, false) && breakpoint_(w); };
      if (machine_.runUntil(*next + 1, limits) == StopReason::Breakpoint) {
        broke_ = true;
        forwardDiagnostics();
        state_ = State::Draining;
        return;
      }
    } else {
      machine_.stepTimestamp();
    }
    const auto events = machine_.drainEvents();
    track(events);
    forwardDiagnostics();
    if (!client_ || events.empty()) {
      lastTarget_ = std::max(lastTarget_, due);
      continue;
    }
    const uint64_t current = clock_.steady();
    uint64_t tag = unixToOscTime(epochSystem_ + (due - epochSteady_));
    if (due < current) {
      ++late_;
      tag = kImmediately;
      report_(Diagnostic{Code::LATE, Severity::Warning, "bundle sent " + std::to_string((current - due) / 1000) + " us late", {}, *next});
    }
    lastTarget_ = std::max(lastTarget_, due);
    if (!client_->submit(machine_.program(), events, tag, due)) {
      freeze();
      stopSound();
      return;
    }
  }
}

void Player::poll() {
  if (client_ && client_->connected() && !client_->service()) {
    if (state_ == State::Playing || state_ == State::Draining) freeze();
    return;
  }
  const uint64_t now = clock_.steady();
  if (state_ == State::Playing) schedule(now);
  if (state_ == State::Draining && now > lastTarget_) {
    if (broke_) {  // everything submitted has sounded, the open tick stays unplayed
      stopSound();
      checkpoints_.clear();
      edits_.clear();
      position_ = machine_.state().tick;
      state_ = State::Stopped;
    } else if (machine_.halted() ? (!client_ || client_->voiceCount() == 0 || machine_.state().halt != Halt::Finished) : now >= target(bound_)) {
      stopSound();
      position_ = machine_.state().published;
      state_ = State::Finished;
    }
  }
}

bool Player::stepInstruction() {
  if (state_ == State::Playing || state_ == State::Draining) return false;
  broke_ = false;
  const bool ok = machine_.stepInstruction();
  track(machine_.drainEvents());
  forwardDiagnostics();
  position_ = std::max(position_, machine_.state().phase == Phase::Between ? machine_.state().published : machine_.state().tick);
  state_ = State::Stopped;
  return ok;
}

bool Player::stepTimestamp() {
  if (state_ == State::Playing || state_ == State::Draining) return false;
  broke_ = false;
  const bool ok = machine_.stepTimestamp();
  track(machine_.drainEvents());
  forwardDiagnostics();
  position_ = std::max(position_, machine_.state().phase == Phase::Between ? machine_.state().published : machine_.state().tick);
  state_ = State::Stopped;
  return ok;
}

std::optional<uint64_t> Player::queueEdit(int32_t x, int32_t y, const std::string& text, Diagnostic& error) {
  // During a rest the machine idles far behind the clock, so "unsubmitted" also means beyond
  // the scheduling horizon.
  uint64_t notBefore = position_;
  if (state_ == State::Playing)
    notBefore = nanosecondsToTick(clock_.steady() + options_.horizon - std::min(clock_.steady() + options_.horizon, epochSteady_) + base_ + 1,
                                  machine_.program().milliBpm, machine_.program().ppqn);
  const auto tick = machine_.queueEdit(x, y, text, notBefore, error);
  if (tick && state_ == State::Playing) edits_.push_back({*tick, x, y, text});
  if (tick && state_ == State::Finished) state_ = State::Stopped;
  return tick;
}

// ---- Command-line playback ---------------------------------------------------------------

LiveResult playLive(ProgramPtr program, const LiveOptions& options) {
  LiveResult result;
  SystemClock clock;
  std::string error;
  auto transport = openUdp(options.port, error);
  if (!transport) {
    options.report(Diagnostic{Code::TRANSPORT, Severity::Error, error});
    result.reason = "no-socket";
    return result;
  }
  Player player(std::move(program), clock, {}, options.report);
  if (!player.attach(std::move(transport), options.documentDirectory)) {
    result.reason = "not-connected";
    return result;
  }
  result.serverVersion = player.client()->serverVersion();
  player.setBound(options.until);
  if (!player.play()) {
    result.reason = "not-started";
    return result;
  }
  result.reason = "finished";
  while (player.state() == Player::State::Playing || player.state() == Player::State::Draining) {
    if (options.interrupt && options.interrupt()) {
      result.reason = "interrupted";
      break;
    }
    player.poll();
    clock.wait(5'000'000);
  }
  result.started = player.client()->started();
  result.ended = player.client()->ended();
  result.late = player.late();
  result.transportOk = player.attached();
  if (!result.transportOk) result.reason = "disconnected";
  else if (player.state() == Player::State::Stopped) { result.reason = "transport-error"; result.transportOk = false; }
  const auto& s = player.machine().state();
  result.runtimeOk = s.totals.faults == 0 && s.halt != Halt::Deadlock && s.halt != Halt::Limit;
  player.detach();
  return result;
}

}  // namespace helix::sc
