#include <random>

#include "../support.hpp"

using namespace support;

namespace {
// Exercises forks, messages, barriers, voices, private colour edits, region counts and faults.
std::string busy() {
  return source("collision SWAP\nseed 9\nbarrier b 2\n" + std::string(kInstruments) +
                    "walker A 0 0 E RELATIVE glass\nwalker B 0 1 E FREE ping\nwalker C 0 2 E ABSOLUTE\n",
                "[1.0]HOLD [2.1]FORK(SE) [2.0]{visits+n} [1.0]BROADCAST(t) SHUFFLE(4,3,4,2) SYNC(b) PLAY(3) SEND(amplitude,r1*99) RELEASE WAIT(2)\n"
                "[1.0]PLAY(2) [3.0]? RECV STORE(1,r1+s) ROLLX(0,3,10,2,1) SYNC(b) [4.0]{area} $ PLAY(5) .\n"
                "WAIT(1) 5 3 {t} h [1.0]{visits} TRACE(edge) INVERT(2,3,6,2) BROADCAST(k) DISTANCE(1)\n"
                ". [1.0,3]. [1.0]. [1.0]. . [2.0,1]R [2.0]L > [5.0]BR(NE,W) .\n"
                "^ ^ [grey,4]^ ^ ^ ^ ^ ^ [white]. ^\n");
}
}  // namespace

TEST(snapshot, trace_is_independent_of_chunk_size) {
  const auto p = build(busy());
  Machine whole(p);
  whole.setTracing(true);
  const std::string want = traceAll(whole, 200);
  CHECK(want.size() > 20000);
  for (uint64_t chunk : {1, 3, 17, 1000}) {
    Machine m(p);
    m.setTracing(true);
    CHECK(traceAll(m, 200, chunk) == want);
    m.reset();
    CHECK(traceAll(m, 200) == want);
  }
  Machine ticks(p);
  ticks.setTracing(true);
  std::string byTick;
  while (ticks.nextTick().value_or(200) < 200 && ticks.stepTimestamp())
    for (const auto& r : ticks.drainTrace()) byTick += traceJson(r, *p) + "\n";
  CHECK(byTick == want.substr(0, byTick.size()));
  CHECK(byTick.size() > want.size() - 2000);
}
TEST(snapshot, D01_restore_anywhere_matches_uninterrupted_run) {
  const auto p = build(busy());
  Machine m(p);
  m.setTracing(true);
  int midRound = 0;
  for (int stop = 0; stop < 400 && !m.halted(); ++stop) {
    if (!m.stepInstruction()) break;
    if (stop % 7 != 0) continue;
    const Snapshot s = m.snapshot();
    midRound += m.state().phase == Phase::Running && m.state().cursor > 0;
    const std::string bytes = s.serialise();
    std::string error;
    const auto loaded = Snapshot::deserialise(p, bytes, error);
    if (!loaded) check::fail(__FILE__, __LINE__, error);
    REQUIRE(loaded.has_value());
    CHECK(loaded->serialise() == bytes);
    Machine direct(p), viaBytes(p);
    REQUIRE(direct.restore(s) && viaBytes.restore(*loaded));
    direct.setTracing(true);
    viaBytes.setTracing(true);
    const uint64_t until = m.state().tick + 12;
    const std::string want = traceAll(direct, until);
    CHECK(traceAll(viaBytes, until) == want);
    CHECK(viaBytes.snapshot().serialise() == direct.snapshot().serialise());
  }
  CHECK(midRound > 10);
}
TEST(snapshot, carries_pending_edits_and_extended_operands) {
  const auto p = build(busy());
  Machine m(p);
  m.runUntil(3);
  Diagnostic error;
  REQUIRE(m.queueEdit(3, 4, "[7.1,2]TRACE(visits*1000+t)", 6, error).has_value());
  std::string why;
  const auto s = Snapshot::deserialise(p, m.snapshot().serialise(), why);
  REQUIRE(s.has_value());
  Machine n(p);
  n.restore(*s);
  m.setTracing(true);
  n.setTracing(true);
  CHECK(traceAll(m, 60) == traceAll(n, 60));
  CHECK_EQ(n.spell(n.state().grid.at(3, 4)), m.spell(m.state().grid.at(3, 4)));
}
TEST(snapshot, rejects_foreign_and_damaged_bytes) {
  const auto p = build(busy());
  const auto other = build(busy() + "// changed\n");
  Machine m(p);
  for (int i = 0; i < 40; ++i) m.stepInstruction();
  const std::string bytes = m.snapshot().serialise();
  std::string error;
  CHECK(!Snapshot::deserialise(other, bytes, error).has_value());
  CHECK(!Machine(other).restore(m.snapshot()));
  std::string version = bytes;
  version[8] = 2;
  CHECK(!Snapshot::deserialise(p, version, error).has_value());
  CHECK(!Snapshot::deserialise(p, "", error).has_value());
  CHECK(!Snapshot::deserialise(p, bytes + "x", error).has_value());
  for (size_t cut = 0; cut < bytes.size(); cut += 97) CHECK(!Snapshot::deserialise(p, std::string_view(bytes).substr(0, cut), error).has_value());
  // Random damage is either rejected or yields a state that runs without undefined behaviour.
  std::mt19937 rng(21);
  const size_t header = 8 + 4 + 4 + p->source.size();
  for (int i = 0; i < 1500; ++i) {
    std::string bad = bytes;
    for (unsigned k = 1 + rng() % 3; k > 0; --k) bad[header + rng() % (bad.size() - header)] = static_cast<char>(rng() % 256);
    const auto s = Snapshot::deserialise(p, bad, error);
    if (!s) continue;
    Machine n(p);
    n.restore(*s);
    RunLimits l;
    l.maxSteps = 60;
    n.runUntil(UINT64_MAX, l);
  }
}
