#include "helix/sc/client.hpp"

#include <algorithm>

#include "helix/tempo.hpp"

namespace helix::sc {

void Client::problem(Code code, Severity severity, std::string message) {
  if (report_) report_(Diagnostic{code, severity, std::move(message)});
}

bool Client::send(const OscMessage& m) {
  const Bytes b = encodeMessage(m);
  if (b.size() <= kMaxDatagram && transport_.send(b)) return true;
  problem(Code::TRANSPORT, Severity::Error, "cannot send " + m.address);
  return false;
}

// match returns 1 on success, -1 on failure and 0 to keep waiting.
bool Client::await(const std::function<int(const OscMessage&)>& match, const char* what, const OscMessage* resend) {
  const uint64_t end = clock_.steady() + options_.operationTimeout;
  uint64_t again = clock_.steady() + 500'000'000;
  for (uint64_t now = clock_.steady(); now < end; now = clock_.steady()) {
    if (resend != nullptr && now >= again) {  // only for idempotent queries
      transport_.send(encodeMessage(*resend));
      again = now + 500'000'000;
    }
    const auto datagram = transport_.receive(std::min<uint64_t>(end - now, 5'000'000));
    if (!datagram) continue;
    const auto packet = decodePacket(*datagram);
    if (!packet) continue;
    int result = 0;
    for (const OscMessage& m : packet->messages) {
      if (result == 0) result = match(m);
      handle(m);
    }
    if (result != 0) return result > 0;
  }
  problem(Code::TIMEOUT, Severity::Error, std::string("no reply to ") + what + " within " +
                                              std::to_string(options_.operationTimeout / 1'000'000) + " ms");
  return false;
}

bool Client::connect() {
  connected_ = false;
  while (transport_.receive(0)) {}  // replies to an earlier session
  const OscMessage status{"/status", {}};
  if (!send(status)) return false;
  if (!await([](const OscMessage& m) { return m.address == "/status.reply" ? 1 : 0; }, "/status", &status)) return false;
  if (!send({"/notify", {int32_t{1}}})) return false;
  std::string failure;
  std::optional<int32_t> id;
  const bool ok = await([&](const OscMessage& m) {
    if (m.string(0) != "/notify") return 0;
    if (m.address == "/fail") { failure = m.string(1).value_or("refused"); return -1; }
    if (m.address != "/done") return 0;
    id = m.integer(1);
    return 1;
  }, "/notify");
  if (!ok) {
    if (!failure.empty()) problem(Code::TRANSPORT, Severity::Error, "the server refused notification: " + failure);
    return false;
  }
  // Node IDs are (clientID << 26) | local, which leaves room for exactly 32 clients.
  if (!id || *id < 0 || *id > 31) {
    problem(Code::TRANSPORT, Severity::Error, "the server's client ID does not fit the 32-client node ID layout");
    send({"/notify", {int32_t{0}}});
    return false;
  }
  clientId_ = *id;
  if (residue_.clientId == clientId_) {
    nextLocal_ = std::max(nextLocal_, residue_.nextLocal);
    if (residue_.group != 0) send({"/n_free", {residue_.group}});
  }
  residue_ = {};
  if (!send({"/version", {}})) return false;
  version_.clear();
  connected_ = true;
  unanswered_.reset();
  lastPing_ = clock_.steady();
  return sync();  // the version reply arrives before this completes
}

bool Client::sync() {
  const int32_t token = nextToken_;
  nextToken_ = nextToken_ == INT32_MAX ? 1 : nextToken_ + 1;
  if (!send({"/sync", {token}})) return false;
  return await([&](const OscMessage& m) { return m.address == "/synced" && m.integer(0) == token ? 1 : 0; }, "/sync");
}

bool Client::loadDefinition(const std::string& path, const Bytes& bytes) {
  // Some systems refuse loopback datagrams above 9216 bytes, so larger files go by path.
  OscMessage load{"/d_recv", {bytes}};
  if (bytes.empty() || encodeMessage(load).size() > kMaxDefinitionDatagram) load = {"/d_load", {path}};
  const std::string command = load.address;
  if (!send(load)) return false;
  std::string failure;
  const bool ok = await([&](const OscMessage& m) {
    if (m.string(0) != command) return 0;
    if (m.address == "/fail") { failure = m.string(1).value_or("unknown reason"); return -1; }
    return m.address == "/done" ? 1 : 0;
  }, command.c_str());
  if (!failure.empty()) problem(Code::TRANSPORT, Severity::Error, "the server could not load " + path + ": " + failure);
  return ok;
}

int32_t Client::allocate() {
  if (nextLocal_ >= (1u << 26)) return -1;
  return static_cast<int32_t>((static_cast<uint32_t>(clientId_) << 26) | nextLocal_++);
}

bool Client::openGroup() {
  std::string failure;
  // An ID may still belong to a crashed session, so step well past a collision and try again.
  for (int attempt = 0; attempt < 8; ++attempt) {
    const int32_t id = allocate();
    if (id < 0) {
      problem(Code::TRANSPORT, Severity::Error, "node IDs are exhausted, reconnect to continue");
      return false;
    }
    if (!send({"/g_new", {id, int32_t{1}, int32_t{0}}})) return false;
    const int32_t token = nextToken_++;
    if (!send({"/sync", {token}})) return false;
    failure.clear();
    const bool answered = await([&](const OscMessage& m) {
      if (m.address == "/fail" && m.string(0) == "/g_new") failure = m.string(1).value_or("refused");
      return m.address == "/synced" && m.integer(0) == token ? 1 : 0;
    }, "/g_new");
    if (!answered) return false;
    if (failure.empty()) {
      group_ = id;
      return true;
    }
    nextLocal_ = std::min(nextLocal_ + (1u << 16), 1u << 26);
  }
  problem(Code::TRANSPORT, Severity::Error, "the server refused the private group: " + failure);
  return false;
}

void Client::closeGroup() {
  if (group_ != 0 && connected_) send({"/n_free", {group_}});  // frees everything inside it
  group_ = 0;
  nodes_.clear();
  voices_.clear();
  kept_.clear();
  stolen_ = 0;
}

void Client::disconnect() {
  closeGroup();
  if (connected_) send({"/notify", {int32_t{0}}});
  connected_ = false;
}

void Client::handle(const OscMessage& m) {
  unanswered_.reset();
  if (m.address == "/n_end") {
    const auto it = m.integer(0) ? nodes_.find(*m.integer(0)) : nodes_.end();
    if (it == nodes_.end()) return;  // foreign or from an earlier generation
    if (it->second.freed) --stolen_;
    ++ended_;
    const auto voice = voices_.find(it->second.voice);
    if (voice != voices_.end() && voice->second == it->first) voices_.erase(voice);
    nodes_.erase(it);
  } else if (m.address == "/version.reply") {
    version_ = m.string(0).value_or("scsynth") + " " + std::to_string(m.integer(1).value_or(0)) + "." +
               std::to_string(m.integer(2).value_or(0)) + m.string(3).value_or("");
  } else if (m.address == "/status.reply") {
    status_ = std::to_string(m.integer(2).value_or(0)) + " synths, " + std::to_string(m.integer(3).value_or(0)) + " groups";
  } else if (m.address == "/fail" && group_ != 0) {
    // Expected after a group was freed with bundles still queued, otherwise worth reporting.
    const std::string command = m.string(0).value_or("?");
    if (command == "/s_new") problem(Code::TRANSPORT, Severity::Warning, "the server reports " + command + ": " + m.string(1).value_or(""));
  }
}

void Client::forceFree(int32_t id, std::vector<OscMessage>& out) {
  Node& n = nodes_.at(id);
  if (n.freed) return;
  n.freed = true;
  ++stolen_;
  voices_.erase(n.voice);
  out.push_back({"/n_free", {id}});
}

void Client::steal(std::vector<OscMessage>& out) {
  const auto rank = [](const Node& n) { return std::tuple(!n.releasing, n.releasing ? n.deadline : n.onset, n.voice); };
  const std::pair<const int32_t, Node>* victim = nullptr;
  for (const auto& entry : nodes_)
    if (!entry.second.freed && (victim == nullptr || rank(entry.second) < rank(victim->second))) victim = &entry;
  if (victim == nullptr) return;
  problem(Code::VOICE_STOLEN, Severity::Warning, "voice " + std::to_string(victim->second.voice) + " was freed, the limit is " +
                                                     std::to_string(options_.maxVoices) + " voices");
  forceFree(victim->first, out);
}

bool Client::submit(const Program& program, const std::vector<Event>& events, uint64_t timeTag, uint64_t target) {
  if (!connected_ || group_ == 0) return false;
  std::vector<OscMessage> out;
  for (const Event& e : events) {
    const auto found = voices_.find(e.voice);
    switch (e.op) {
      case EventOp::Start: {
        if (e.suppressed) break;
        const InstrumentDecl& i = program.instruments[static_cast<size_t>(e.instrument)];
        const auto hz = i.freq.empty() ? std::nullopt : frequency(e.root, e.fifths, e.octaves);
        if (!hz && !i.freq.empty()) break;
        // A persistent instrument keeps one node per walker and retunes it.
        const auto kept = i.persistent ? kept_.find({e.walker, e.instrument}) : kept_.end();
        const auto alive = kept == kept_.end() ? nodes_.end() : nodes_.find(kept->second);
        const bool reuse = alive != nodes_.end() && !alive->second.freed;
        while (!reuse && voiceCount() >= options_.maxVoices) steal(out);
        const int32_t id = reuse ? alive->first : allocate();
        if (id < 0) {
          problem(Code::TRANSPORT, Severity::Error, "node IDs are exhausted, reconnect to continue");
          return false;
        }
        OscMessage m = reuse ? OscMessage{"/n_set", {id}} : OscMessage{"/s_new", {i.definition, id, int32_t{1}, group_}};
        if (hz) { m.args.emplace_back(i.freq); m.args.emplace_back(static_cast<float>(*hz)); }
        if (i.gated) { m.args.emplace_back(i.gate); m.args.emplace_back(1.0f); }
        if (!i.length.empty()) {
          // Seconds until the release, so the definition can time it to the sample. -1 when unknown.
          const auto from = tickToNanoseconds(e.tick, program.milliBpm, program.ppqn);
          const auto to = e.length == 0 ? std::nullopt : tickToNanoseconds(e.tick + e.length, program.milliBpm, program.ppqn);
          m.args.emplace_back(i.length);
          m.args.emplace_back(from && to ? static_cast<float>(static_cast<double>(*to - *from) / 1e9) : -1.0f);
        }
        if (!reuse && !i.out.empty()) { m.args.emplace_back(i.out); m.args.emplace_back(static_cast<int32_t>(i.outValue)); }
        for (const auto& [name, q] : e.controls)
          for (const ParamBinding& p : i.params)
            if (p.logical == name) {
              m.args.emplace_back(p.control);
              m.args.emplace_back(static_cast<float>(p.minimum + (p.maximum - p.minimum) * q / 65535.0));
            }
        out.push_back(std::move(m));
        ++started_;
        if (reuse) {
          Node& n = alive->second;
          voices_.erase(n.voice);  // an older note on this node can no longer release it
          n.voice = e.voice;
          n.releasing = false;
          n.onset = target;
          n.deadline = 0;
          voices_[e.voice] = id;
          break;
        }
        Node n;
        n.persistent = i.persistent;
        if (i.persistent) kept_[{e.walker, e.instrument}] = id;
        n.voice = e.voice;
        n.walker = e.walker;
        n.instrument = e.instrument;
        n.gated = i.gated;
        n.onset = target;
        n.deadline = i.gated ? 0 : target + options_.watchdog;
        nodes_.emplace(id, n);
        voices_[e.voice] = id;
        break;
      }
      case EventOp::Release: {
        if (found == voices_.end()) break;  // suppressed, stolen or already gone
        Node& n = nodes_.at(found->second);
        const InstrumentDecl& i = program.instruments[static_cast<size_t>(n.instrument)];
        out.push_back({"/n_set", {found->second, i.gate, 0.0f}});
        n.releasing = true;
        n.deadline = target + options_.watchdog;
        voices_.erase(found);
        break;
      }
      case EventOp::Control: {
        if (found == voices_.end()) break;
        const InstrumentDecl& i = program.instruments[static_cast<size_t>(nodes_.at(found->second).instrument)];
        for (const auto& [name, q] : e.controls)
          for (const ParamBinding& p : i.params)
            if (p.logical == name)
              out.push_back({"/n_set", {found->second, p.control, static_cast<float>(p.minimum + (p.maximum - p.minimum) * q / 65535.0)}});
        break;
      }
      case EventOp::StopOneShots: {
        std::vector<int32_t> ids;
        for (const auto& [id, n] : nodes_)
          if (n.walker == e.walker && !n.gated && !n.freed) ids.push_back(id);
        for (int32_t id : ids) forceFree(id, out);
        break;
      }
      case EventOp::Cleanup: {
        std::vector<int32_t> ids;
        for (const auto& entry : nodes_)
          if (!entry.second.freed) ids.push_back(entry.first);
        for (int32_t id : ids) forceFree(id, out);
        break;
      }
      case EventOp::Debug: break;
    }
  }
  if (out.empty()) return true;
  const Bytes bundle = encodeBundle(timeTag, out);
  if (bundle.size() > kMaxDatagram) {
    problem(Code::TRANSPORT, Severity::Error, "one tick needs " + std::to_string(bundle.size()) + " bytes, the atomic limit is 61440");
    return false;
  }
  if (transport_.send(bundle)) return true;
  problem(Code::TRANSPORT, Severity::Error, "cannot send a bundle");
  return false;
}

bool Client::service() {
  if (!connected_) return false;
  while (const auto datagram = transport_.receive(0))
    if (const auto packet = decodePacket(*datagram))
      for (const OscMessage& m : packet->messages) handle(m);
  const uint64_t now = clock_.steady();
  std::vector<OscMessage> overdue;
  std::vector<int32_t> ids;
  for (const auto& [id, n] : nodes_)
    if (!n.freed && n.deadline != 0 && now >= n.deadline) ids.push_back(id);
  for (int32_t id : ids) {
    // A persistent node that has been silent this long is simply retired.
    if (!nodes_.at(id).persistent) problem(Code::OVERDUE, Severity::Warning, "voice " + std::to_string(nodes_.at(id).voice) + " did not end by itself and was freed");
    forceFree(id, overdue);
  }
  if (!overdue.empty()) transport_.send(encodeBundle(kImmediately, overdue));
  if (now - lastPing_ >= options_.statusInterval) {
    lastPing_ = now;
    if (!unanswered_) unanswered_ = now;
    transport_.send(encodeMessage({"/status", {}}));
  }
  if (unanswered_ && now - *unanswered_ > options_.operationTimeout) {
    connected_ = false;
    problem(Code::TRANSPORT, Severity::Error, "the server stopped replying, reconnect explicitly to continue");
    return false;
  }
  return true;
}

}  // namespace helix::sc
