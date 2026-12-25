#pragma once
#include <algorithm>
#include <map>
#include <set>

#include "../support.hpp"
#include "helix/sc/player.hpp"

namespace fake {
using namespace helix;
using namespace helix::sc;
inline constexpr uint64_t kMs = 1'000'000;

struct FakeClock final : Clock {
  uint64_t now = 5'000 * kMs;
  uint64_t steady() override { return now; }
  uint64_t system() override { return now + 1'700'000'000'000'000'000ull; }
  void wait(uint64_t ns) override { now += ns; }
};

struct Behaviour {
  int32_t clientId = 3;
  bool answerStatus = true, answerNotify = true, answerSync = true, failLoad = false, failGroup = false;
  int dropFirstStatus = 0;
  uint64_t replyDelay = 1 * kMs, releaseTime = 40 * kMs;
  bool endNodes = true;  // whether released synths ever finish
};

// Models the parts of scsynth the client relies on, including timed bundles.
struct World {
  explicit World(FakeClock& c) : clock(c) { nodes[1] = {0, "group", {}, 0}; nodes[777] = {1, "foreign", {}, 0}; }
  struct Node { int32_t parent; std::string def; std::map<std::string, float> controls; uint64_t started; };
  struct Sent { uint64_t at, timeTag; std::vector<OscMessage> messages; };
  struct Timed { std::vector<OscMessage> messages; };

  FakeClock& clock;
  Behaviour b;
  std::map<int32_t, Node> nodes;
  std::vector<Sent> sent;
  std::vector<std::pair<uint64_t, OscMessage>> executed;
  std::multimap<uint64_t, Timed> queue;      // steady time to bundle
  std::multimap<uint64_t, OscMessage> outbox;
  std::multimap<uint64_t, int32_t> ending;
  size_t peak = 0;
  bool dead = false;

  void reply(OscMessage m) { outbox.emplace(clock.now + b.replyDelay, std::move(m)); }
  uint64_t fromTag(uint64_t tag) const {
    const uint64_t s = (tag >> 32) - 2208988800ull;
    const uint64_t ns = ((tag & 0xffffffffu) * 1'000'000'000ull + (1ull << 31)) >> 32;
    return s * 1'000'000'000ull + ns - 1'700'000'000'000'000'000ull;
  }
  void remove(int32_t id) {
    std::vector<int32_t> children;
    for (const auto& [n, node] : nodes) if (node.parent == id) children.push_back(n);
    for (int32_t c : children) remove(c);
    if (nodes.erase(id)) reply({"/n_end", {id, int32_t{0}, int32_t{-1}, int32_t{-1}, int32_t{0}}});
  }
  void run(const OscMessage& m) {
    executed.emplace_back(clock.now, m);
    const auto i = [&](size_t k) { return m.integer(k).value_or(-1); };
    if (m.address == "/status") {
      if (b.dropFirstStatus > 0) { --b.dropFirstStatus; return; }
      if (b.answerStatus) reply({"/status.reply", {int32_t{1}, int32_t{0}, int32_t{0}, int32_t{2}, int32_t{0}, 0.1f, 0.2f, 48000.0, 48000.1}});
    } else if (m.address == "/notify") {
      if (b.answerNotify && i(0) == 1) reply({"/done", {std::string("/notify"), b.clientId, int32_t{32}}});
    } else if (m.address == "/version") {
      reply({"/version.reply", {std::string("scsynth"), int32_t{3}, int32_t{14}, std::string(".1"), std::string("fake"), std::string("0")}});
    } else if (m.address == "/sync") {
      if (b.answerSync) reply({"/synced", {i(0)}});
    } else if (m.address == "/d_load") {
      if (b.failLoad) reply({"/fail", {std::string("/d_load"), std::string("file not found")}});
      else reply({"/done", {std::string("/d_load")}});
    } else if (m.address == "/d_recv") {
      if (b.failLoad) reply({"/fail", {std::string("/d_recv"), std::string("bad file")}});
      else reply({"/done", {std::string("/d_recv")}});
    } else if (m.address == "/g_new") {
      if (b.failGroup || nodes.contains(i(0))) reply({"/fail", {std::string("/g_new"), std::string("duplicate node ID")}});
      else nodes[i(0)] = {i(2), "group", {}, clock.now};
    } else if (m.address == "/s_new") {
      if (!nodes.contains(i(3))) { reply({"/fail", {std::string("/s_new"), std::string("Group not found")}}); return; }
      Node n{i(3), *m.string(0), {}, clock.now};
      for (size_t k = 4; k + 1 < m.args.size(); k += 2) n.controls[*m.string(k)] = number(m.args[k + 1]);
      if (!nodes.emplace(i(1), n).second) reply({"/fail", {std::string("/s_new"), std::string("duplicate node ID")}});
      reply({"/n_go", {i(1), i(3), int32_t{-1}, int32_t{-1}, int32_t{0}}});
      size_t synths = 0;
      for (const auto& [id, node] : nodes) synths += node.def != "group" && id != 777;
      peak = std::max(peak, synths);
    } else if (m.address == "/n_set") {
      if (!nodes.contains(i(0))) return;
      for (size_t k = 1; k + 1 < m.args.size(); k += 2) {
        nodes[i(0)].controls[*m.string(k)] = number(m.args[k + 1]);
        if (*m.string(k) == "gate" && b.endNodes) ending.emplace(clock.now + b.releaseTime, i(0));
      }
    } else if (m.address == "/n_free") {
      for (size_t k = 0; k < m.args.size(); ++k) remove(i(k));
    }
  }
  static float number(const OscArg& a) { return a.index() == 0 ? static_cast<float>(std::get<int32_t>(a)) : std::get<float>(a); }
  // Executes everything due by the present, in time order.
  void settle() {
    const uint64_t present = clock.now;
    for (;;) {
      const uint64_t q = queue.empty() ? UINT64_MAX : queue.begin()->first, e = ending.empty() ? UINT64_MAX : ending.begin()->first;
      if (std::min(q, e) > present) break;
      clock.now = std::min(q, e);
      if (q <= e) {
        const auto messages = std::move(queue.begin()->second.messages);
        queue.erase(queue.begin());
        for (const auto& m : messages) run(m);
      } else {
        const int32_t id = ending.begin()->second;
        ending.erase(ending.begin());
        remove(id);
      }
    }
    clock.now = present;
  }
  int count(const std::string& address) const {
    int n = 0;
    for (const auto& s : sent) for (const auto& m : s.messages) n += m.address == address;
    return n;
  }
  std::vector<const Node*> synths() const {
    std::vector<const Node*> out;
    for (const auto& [id, n] : nodes) if (n.def != "group" && id != 777) out.push_back(&n);
    return out;
  }
};

struct FakeTransport final : Transport {
  explicit FakeTransport(World& w) : world(w) {}
  World& world;
  bool send(std::span<const uint8_t> d) override {
    if (d.size() > kMaxDatagram) return false;
    const auto p = decodePacket(d);
    REQUIRE(p.has_value());
    world.sent.push_back({world.clock.now, p->bundle ? p->timeTag : 0, p->messages});
    if (world.dead) return true;
    world.settle();
    if (p->bundle && p->timeTag != kImmediately && world.fromTag(p->timeTag) > world.clock.now) world.queue.emplace(world.fromTag(p->timeTag), World::Timed{p->messages});
    else for (const auto& m : p->messages) world.run(m);
    return true;
  }
  std::optional<Bytes> receive(uint64_t timeout) override {
    if (world.dead) { world.clock.now += timeout; return std::nullopt; }
    world.settle();
    if (world.outbox.empty() || world.outbox.begin()->first > world.clock.now) {
      if (timeout == 0) return std::nullopt;
      const uint64_t next = world.outbox.empty() ? UINT64_MAX : world.outbox.begin()->first;
      world.clock.now = std::min(world.clock.now + timeout, next);
      world.settle();
      if (world.outbox.empty() || world.outbox.begin()->first > world.clock.now) return std::nullopt;
    }
    const Bytes b = encodeMessage(world.outbox.begin()->second);
    world.outbox.erase(world.outbox.begin());
    return b;
  }
};

inline Bytes synthDef(const std::string& name, const std::vector<std::string>& controls, uint32_t version = 2) {
  Bytes o;
  const auto u = [&](uint32_t v, int n) { for (int s = (n - 1) * 8; s >= 0; s -= 8) o.push_back(static_cast<uint8_t>(v >> s)); };
  const auto str = [&](const std::string& s) { u(static_cast<uint32_t>(s.size()), 1); o.insert(o.end(), s.begin(), s.end()); };
  u(0x53436766, 4); u(version, 4); u(1, 2);
  str(name);
  u(1, 4); u(0x3f800000, 4);
  const auto n = static_cast<uint32_t>(controls.size());
  u(n, 4); for (uint32_t i = 0; i < n; ++i) u(0, 4);
  u(n, 4); for (uint32_t i = 0; i < n; ++i) { str(controls[i]); u(i, 4); }
  u(2, 4);
  str("Control"); u(1, 1); u(0, 4); u(n, 4); u(0, 2); for (uint32_t i = 0; i < n; ++i) u(1, 1);
  str("Out"); u(2, 1); u(2, 4); u(0, 4); u(0, 2); u(0, 4); u(0, 4); u(0xffffffff, 4); u(0, 4);
  u(0, 2);
  return o;
}

struct Rig {
  std::filesystem::path directory;
  FakeClock clock;
  World world{clock};
  std::vector<Diagnostic> reports;
  Player player;

  explicit Rig(const std::string& source, PlayerOptions options = {})
      : directory(prepare()), player(support::build(source), clock, options, [this](const Diagnostic& d) { reports.push_back(d); }) {}
  static std::filesystem::path prepare() {
    const auto d = std::filesystem::temp_directory_path() / "helix-fake-assets";
    std::filesystem::create_directories(d / "defs");
    write(d / "defs/glass.scsyndef", synthDef("glass", {"freq", "gate", "out", "amp", "pan"}));
    write(d / "defs/ping.scsyndef", synthDef("ping", {"freq", "amp"}));
    return d;
  }
  static void write(const std::filesystem::path& p, const Bytes& b) {
    // Suites may run at the same time, so replace the file in one step.
    const auto t = p.string() + "." + std::to_string(reinterpret_cast<uintptr_t>(&b)) + ".tmp";
    { std::ofstream f(t, std::ios::binary); f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); }
    std::filesystem::rename(t, p);
  }
  bool attach() { return player.attach(std::make_unique<FakeTransport>(world), directory); }
  void run(uint64_t ms) {
    for (const uint64_t end = clock.now + ms * kMs; clock.now < end;) { player.poll(); clock.wait(5 * kMs); }
    world.settle();
  }
  bool reported(Code c) const { return support::saw(reports, c); }
};
}  // namespace fake
