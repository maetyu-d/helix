#include "../support.hpp"

using namespace support;

namespace {
std::vector<std::string> ops(const std::vector<Event>& events) {
  std::vector<std::string> out;
  for (const auto& e : events) out.push_back(std::to_string(e.tick) + ":" + std::string(eventOpName(e.op)) + ":" + std::to_string(e.voice));
  return out;
}
using Strings = std::vector<std::string>;
}  // namespace

TEST(scheduler, S01_simultaneous_writes) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE\nwalker C 0 2 E FREE",
                      "0 3 7 p {cell(0,3)} @\n0 3 9 p {cell(0,3)} @\n{cell(0,3)} FORK(E) $ @ @ @\n. . . . . .\n");
  m.prepare();
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{7});
  CHECK_EQ(m.walker(2)->stack, std::vector<int32_t>{9});
  CHECK_EQ(m.walker(3)->stack.at(0), 0);
  CHECK_EQ(m.state().grid.at(0, 3).value, 9);
}
TEST(scheduler, next_round_sees_highest_writer) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE\nwalker C 0 2 E FREE",
                      "0 3 7 p @ @\n0 3 9 p @ @\nFORK(S) @ @ @ @ @\n. . . . . .\n{cell(0,3)} @ @ @ @ @\n@ @ @ @ @ @\n");
  // C forks south from (0,2). The child lands on (0,3), a dot, then heads to (0,4) next round.
  m.runUntil(1);
  CHECK_EQ(m.walker(4)->stack, (std::vector<int32_t>{0, 9}));
}
TEST(scheduler, S03_broadcast_wakes_next_round) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "RECV {t*10+1} @\nBROADCAST(42) @ @\n");
  m.setTracing(true);
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{42, 1}));
  CHECK_EQ(m.walker(1)->executed, 3u);
  CHECK(m.walker(1)->inbox.empty());
  uint32_t round = 0;
  for (const auto& r : m.drainTrace())
    if (r.kind == TraceRecord::Kind::Step && r.walker == 1) round = r.round;
  CHECK_EQ(round, 1u);
}
TEST(scheduler, messages_keep_commit_order) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE\nwalker C 0 2 E FREE",
                      "WAIT(1) RECV RECV RECV @\nBROADCAST(1) BROADCAST(2) @ @ @\nBROADCAST(3) @ @ @ @\n");
  m.runUntil(2);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{1, 2, 3}));
}
TEST(scheduler, S04_join_cycle_deadlocks) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "JOIN(2) @\nJOIN(1) @\n");
  CHECK(m.runUntil(10) == StopReason::Halted);
  CHECK(m.state().halt == Halt::Deadlock);
  const auto d = m.drainDiagnostics();
  REQUIRE(d.size() == 1);
  CHECK(d[0].message.find("1 JOIN(2)") != std::string::npos);
  CHECK(d[0].message.find("2 JOIN(1)") != std::string::npos);
}
TEST(scheduler, join_rules) {
  Machine ended = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "WAIT(5) JOIN(2) @\n@ @ @\n");
  ended.runUntil(10);
  CHECK(ended.walker(1)->status == Status::Ended);
  Machine waits = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "JOIN(2) {t} @\nWAIT(7) @ @\n");
  waits.runUntil(10);
  CHECK_EQ(waits.walker(1)->stack, std::vector<int32_t>{7});
  Machine self = machine("walker A 0 0 E FREE", "JOIN(1) @");
  self.runUntil(1);
  CHECK(saw(self.drainDiagnostics(), Code::SELF_JOIN));
  Machine unknown = machine("walker A 0 0 E FREE", "KILL(9) @");
  unknown.runUntil(1);
  CHECK(saw(unknown.drainDiagnostics(), Code::UNKNOWN_WALKER));
}
TEST(scheduler, S05_fork_is_independent) {
  Machine m = machine(std::string(kInstruments) + "walker A 0 0 E FREE glass", "7 HOLD FORK(S) 1 + @\n. . SET(amplitude,9) . . .\n. . {v} . . .\n. . @ . . .\n");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{7, 3}));  // child ID 2 plus one
  CHECK_EQ(m.walker(2)->stack, (std::vector<int32_t>{7, 0, 0}));
  CHECK_EQ(m.walker(1)->banks[0][0], 16384);
  CHECK_EQ(m.walker(2)->banks[0][0], 9);
  CHECK_EQ(m.walker(2)->parent, 1u);
  CHECK(m.walker(2)->prng == seedFor(1, 2));
  CHECK_EQ(ops(m.drainEvents()), (Strings{"0:start:1", "0:release:1"}));  // only the parent owns it
}
TEST(scheduler, spawn_uses_defaults) {
  Machine m = machine("walker A 0 0 E RELATIVE", "3 SPAWN(1,1,W) @ .\n@ [3.0]{x*10+d} . .\n");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{3, 2}));
  CHECK_EQ(m.walker(2)->stack, std::vector<int32_t>{14});
  CHECK_EQ(m.walker(2)->u, -1);
  Machine black = machine("walker A 0 0 E FREE", "SPAWN(1,0,E) [black]. @");
  black.runUntil(1);
  CHECK(saw(black.drainDiagnostics(), Code::BAD_BIRTH));
}
TEST(scheduler, kill_and_unborn_children) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "KILL(2) @ @\nWAIT(1) WAIT(1) WAIT(1)\n");
  m.runUntil(10);
  CHECK(m.walker(2)->status == Status::Killed);
  Machine unborn = machine("walker A 0 0 E FREE", "FORK(E) KILL(2) JOIN(2) @");
  unborn.runUntil(1);
  CHECK(unborn.walker(1)->status == Status::Ended);
  CHECK(unborn.walker(2) == nullptr);
  CHECK_EQ(unborn.state().totals.births, 0u);
}
TEST(scheduler, barriers_release_complete_groups) {
  Machine m = machine("barrier b 2\nwalker A 0 0 E FREE\nwalker B 0 1 E FREE\nwalker C 0 2 E FREE",
                      "SYNC(b) {t} @\nWAIT(4) SYNC(b) @\nWAIT(6) SYNC(b) @\n");
  CHECK(m.runUntil(20) == StopReason::Halted);
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{4});
  CHECK(m.walker(2)->status == Status::Ended);
  CHECK(m.walker(3)->block == Block::Sync);
  CHECK(m.state().halt == Halt::Deadlock);
}
TEST(scheduler, voices_follow_their_deadlines) {
  Machine m = machine(std::string(kInstruments) + "walker A 0 0 E FREE glass", "PLAY(10) SET(amplitude,70000) PLAY HOLD SEND(amplitude,-5) RELEASE RELEASE @");
  m.runUntil(5000);
  const auto e = m.drainEvents();
  CHECK_EQ(ops(e), (Strings{"0:start:1", "10:release:1", "10:start:2", "970:release:2", "970:start:3", "970:control:3", "970:release:3"}));
  REQUIRE(e.size() == 7);
  CHECK_EQ(e[2].controls[0].second, 65535);
  CHECK_EQ(e[5].controls[0].second, 0);
  CHECK_EQ(e[0].controls[0].first, std::string("amplitude"));
  CHECK_EQ(e[0].controls[1].first, std::string("position"));
  CHECK_EQ(m.walker(1)->eventCount, 3u);
}
TEST(scheduler, normal_end_keeps_play_release_but_fault_closes_it) {
  Machine end = machine(std::string(kInstruments) + "walker A 0 0 E FREE glass\nwalker B 0 1 E FREE glass", "HOLD FORK(E) @ .\n. . . @\n");
  end.runUntil(100);
  CHECK_EQ(ops(end.drainEvents()), (Strings{"0:start:1", "0:release:1"}));
  // B is killed at tick 5 with a PLAY release due at 100 and a one-shot running.
  Machine kill = machine(std::string(kInstruments) + "walker A 0 0 E FREE\nwalker B 0 1 E FREE glass",
                         "WAIT(5) KILL(3) @ .\nHOLD FORK(S) WAIT(50) @\n. PLAY(100) . .\n. . . .\n");
  kill.runUntil(200);
  CHECK_EQ(ops(kill.drainEvents()), (Strings{"0:start:1", "0:start:2", "5:release:2", "50:release:1"}));
  Machine fault = machine(std::string(kInstruments) + "walker A 0 0 E FREE ping", "PLAY(5) HOLD @");
  fault.runUntil(10);
  CHECK_EQ(ops(fault.drainEvents()), (Strings{"0:start:1", "5:stop-oneshots:0"}));
}
TEST(scheduler, fault_discards_the_round) {
  Machine m = machine(std::string(kInstruments) + "walker A 0 0 E FREE glass\nwalker B 0 1 E FREE",
                      "HOLD WAIT(1) RELEASE HOLD FORK(E) 0 2 5 p STORE(99,0)\nWAIT(2) @ @ @ @ @ @ @ @ @\n. . . . . . . . . .\n");
  m.runUntil(5);
  const auto e = m.drainEvents();
  // The RELEASE and second HOLD of the failed round vanish, then cleanup closes voice 1.
  CHECK_EQ(ops(e), (Strings{"0:start:1", "1:release:1"}));
  CHECK_EQ(m.state().grid.at(0, 2).value, 0);
  CHECK(m.walker(3) == nullptr);
  CHECK_EQ(m.state().totals.births, 0u);
}
TEST(scheduler, parameter_faults) {
  for (const auto& [code, want] : std::vector<std::pair<std::string, Code>>{
           {"PLAY(1)", Code::NO_INSTRUMENT}, {"INST(ping) SET(position,1)", Code::BAD_PARAMETER}, {"INST(ping) HOLD", Code::BAD_PARAMETER},
           {"INST(ping) PLAY(0)", Code::BAD_DURATION}, {"WAIT(-1)", Code::BAD_DURATION}}) {
    Machine m = machine(std::string(kInstruments) + "walker A 0 0 E FREE", code);
    m.runUntil(1);
    CHECK(saw(m.drainDiagnostics(), want));
  }
}
TEST(scheduler, inaudible_pitch_keeps_logical_time) {
  Machine m = machine(std::string(kInstruments) + "walker A 0 0 E FREE glass", "OCT(9) PLAY(5) @");
  m.runUntil(100);
  const auto e = m.drainEvents();
  REQUIRE(e.size() == 2);
  CHECK(e[0].suppressed);
  CHECK_EQ(m.walker(1)->eventCount, 1u);
  CHECK_EQ(e[1].tick, 5u);
  CHECK(saw(m.drainDiagnostics(), Code::FREQUENCY_RANGE));
}
TEST(scheduler, collisions) {
  const auto collide = [](const std::string& mode, const std::string& a, const std::string& b) {
    // Both walkers wait one tick and meet on the centre cell.
    Machine m = machine("collision " + mode + "\nwalker A 0 1 E FREE\nwalker B 2 1 W FREE",
                        ". . .\n" + a + " [grey,5]WAIT(3) " + b + "\n. . .\n");
    m.runUntil(2);
    return m;
  };
  const std::string w = "WAIT(1)";
  CHECK_EQ(collide("PASS", w, w).walker(1)->x, 2);
  Machine bounce = collide("BOUNCE", w, w);
  CHECK_EQ(bounce.walker(1)->x, 0);
  CHECK_EQ(bounce.walker(2)->x, 2);
  Machine mutate = collide("MUTATE", w, w);
  CHECK_EQ(mutate.state().grid.at(1, 1).value, ~5);
  Machine split = collide("SPLIT", w, w);
  REQUIRE(split.walker(3) != nullptr);
  CHECK_EQ(split.walker(3)->dir, 4);
  CHECK_EQ(split.walker(3)->x, 0);
  CHECK_EQ(split.walker(3)->parent, 1u);
  CHECK_EQ(split.state().totals.births, 1u);
  Machine fuse = collide("FUSE", w, w);
  CHECK(fuse.walker(2)->status == Status::Ended);
  CHECK(fuse.walker(1)->status == Status::Active);
}
TEST(scheduler, swap_cross_and_fuse_transfer_state) {
  const auto run = [](const std::string& mode) {
    Machine m = machine("collision " + mode + "\nwalker A 0 0 E FREE\nwalker B 0 2 E FREE",
                        "1 FIFTH(3) WAIT(1) v\n. . . @\n2 OCT(1) WAIT(1) ^\n");
    m.runUntil(2);
    return m;
  };
  // Both sleep on column 3 in rows 0 and 2, then meet at (3,1) in the same round, so no
  // collision applies. The next construction meets at a round start.
  CHECK(run("SWAP").walker(1)->stack == std::vector<int32_t>{1});
  const auto start = [](const std::string& mode) {
    Machine m = machine("collision " + mode + "\nwalker A 0 0 E FREE\nwalker B 4 0 W FREE", "1 WAIT(1) TRACE(0) WAIT(1) 2\n");
    m.runUntil(2);
    return m;
  };
  Machine swap = start("SWAP");
  CHECK_EQ(swap.walker(1)->stack.at(0), 2);
  CHECK_EQ(swap.walker(2)->stack.at(0), 1);
  Machine fuse = start("FUSE");
  CHECK_EQ(fuse.walker(1)->stack.at(1), 2);
  Machine cross = machine("collision CROSS\nwalker A 0 0 E FREE\nwalker B 4 0 W FREE", "FIFTH(3) WAIT(1) @ WAIT(1) OCT(1)\n");
  cross.runUntil(2);
  CHECK_EQ(cross.pitch(*cross.walker(1)), (std::pair<int64_t, int64_t>{0, 1}));
  CHECK_EQ(cross.pitch(*cross.walker(2)), (std::pair<int64_t, int64_t>{3, 0}));
}
TEST(scheduler, merge_fuses_anywhere) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "1 WAIT(1) MERGE(2) MERGE(2) WAIT(1) MERGE(2) @\n5 6 WAIT(9) @ @ @ @\n");
  m.runUntil(5);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{1, 5, 6}));
  CHECK(m.walker(2)->status == Status::Ended);
  CHECK(saw(m.drainDiagnostics(), Code::NO_TARGET));
}
TEST(scheduler, distance_uses_round_start_positions) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "FIFTH(5) DISTANCE(2) DISTANCE(77) @\nFIFTH(9) OCT(2) WAIT(1) @\n");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{0, 0, 0, 0}));
  Machine later = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "WAIT(1) DISTANCE(2) @ @\nFIFTH(9) OCT(2) WAIT(3) @\n");
  later.runUntil(2);
  CHECK_EQ(later.walker(1)->stack, (std::vector<int32_t>{9, 2}));
}
TEST(scheduler, limits_stop_the_session) {
  Machine walkers = machine("walker A 0 0 E FREE", "FORK(E) .");
  walkers.runUntil(1);
  CHECK(walkers.state().halt == Halt::Limit);
  const auto d = walkers.drainDiagnostics();
  CHECK(saw(d, Code::LIMIT_WALKERS));
  Machine rounds = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "RECV BROADCAST(1)\nBROADCAST(1) RECV\n");
  rounds.runUntil(1);
  CHECK(saw(rounds.drainDiagnostics(), Code::LIMIT_ROUNDS));
  Machine events = machine(std::string(kInstruments) + "walker A 0 0 E FREE glass", "HOLD HOLD HOLD SEND(amplitude,1)");
  events.runUntil(1);
  CHECK(saw(events.drainDiagnostics(), Code::LIMIT_EVENTS));
  const auto published = events.drainEvents();
  REQUIRE(published.size() == 1);  // the open tick is discarded
  CHECK(published[0].op == EventOp::Cleanup);
}
TEST(scheduler, edits_apply_at_the_next_unpublished_tick) {
  Machine m = machine("walker A 0 0 E FREE", "WAIT(10) . WAIT(10) .");
  m.setTracing(true);
  m.runUntil(10);
  Diagnostic error;
  CHECK_EQ(m.queueEdit(2, 0, "[1.0]TRACE(t)", 0, error).value_or(99), 1u);
  CHECK_EQ(m.queueEdit(1, 0, "{7}", 9, error).value_or(99), 9u);
  CHECK(!m.queueEdit(9, 0, ".", 0, error).has_value());
  CHECK(!m.queueEdit(0, 0, "[white]>", 0, error).has_value());
  m.runUntil(11);
  CHECK_EQ(m.walker(1)->stack.at(0), 7);
  const auto e = m.drainEvents();
  REQUIRE(e.size() == 1);
  CHECK_EQ(e[0].value, 10);
  CHECK_EQ(m.spell(m.state().grid.at(2, 0)), std::string("[1.0]TRACE(t)"));
  CHECK(m.program().grid.at(2, 0).colour == kGrey);  // the source grid is untouched
  m.reset();
  CHECK(m.state().grid.cells() == m.program().grid.cells());
}
TEST(scheduler, long_fork_chains_stay_bounded) {
  // Each parent ends after forking and its child walks back to the start, forever.
  Machine n = machine("walker A 0 0 E FREE", "> WAIT(1) FORK(S) @\n. . v .\n^ $ < .\n");
  n.runUntil(20000);
  CHECK(n.state().totals.births > 3000);
  CHECK(n.state().walkers.size() <= 2 * 1024 + 130);
}
