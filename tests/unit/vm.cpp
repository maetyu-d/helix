#include "../support.hpp"

using namespace support;

TEST(vm, A03_xorshift) {
  uint32_t s = 1;
  CHECK_EQ(xorshift32(s), 270369u);
  CHECK_EQ(xorshift32(s), 67634689u);
  CHECK_EQ(xorshift32(s), 2647435461u);
  CHECK_EQ(seedFor(1, 1), 1u);
  CHECK_EQ(seedFor(0, 1), 1u);
  CHECK_EQ(seedFor(1, 2), 1u);
}
TEST(vm, A04_stack_fixture) {
  Machine m(build(readAll(HELIX_SOURCE_DIR "/examples/stack.hlx")));
  m.setTracing(true);
  for (int i = 0; i < 14; ++i) REQUIRE(m.stepInstruction());
  CHECK(!m.stepInstruction());
  const Walker& w = *m.walker(1);
  CHECK(w.status == Status::Ended);
  CHECK_EQ(w.stack, std::vector<int32_t>{25});
  CHECK_EQ(w.x, 0);
  CHECK_EQ(w.y, 3);
  CHECK_EQ(w.executed, 14u);
  CHECK_EQ(m.state().tick, 0u);
  CHECK(m.state().halt == Halt::Finished);
  std::string first;
  for (const auto& r : m.drainTrace()) first += traceJson(r, m.program()) + "\n";
  m.reset();
  CHECK_EQ(traceAll(m, UINT64_MAX), first);
}
TEST(vm, M01_mirrors) {
  Machine a = machine("walker A 0 1 E FREE", ". .\n/ .\n");
  a.stepInstruction();
  CHECK_EQ(a.walker(1)->dir, 6);
  Machine b = machine("walker A 0 0 E FREE", "\\ .\n. .\n");
  b.stepInstruction();
  CHECK_EQ(b.walker(1)->dir, 2);
}
TEST(vm, M02_seam) {
  Machine m = machine("walker A 0 0 W RELATIVE", ". . . . . . . . . . . .");
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->x, 11);
  CHECK_EQ(m.walker(1)->u, -1);
  CHECK_EQ(m.walker(1)->z, 0);
}
TEST(vm, seam_without_drift_uses_real_displacement) {
  Machine m = machine("walker A 1 0 W RELATIVE", ". DRIFT(0) . . .");
  m.stepInstruction();  // x=0, u=-1
  CHECK_EQ(m.walker(1)->u, -1);
  m.stepInstruction();  // seam to x=4 adds +4
  CHECK_EQ(m.walker(1)->x, 4);
  CHECK_EQ(m.walker(1)->u, 3);
}
TEST(vm, M03_park_and_resume_once) {
  Machine m = machine("walker A 1 1 E FREE\nwalker B 0 3 E FREE\nboundary wall",
                      "[black]. [black]. [black].\n[black]. 7 [black].\n[black]. [black]. [black].\nWAIT(5) {(t*0+1)} @\n");
  m.setTracing(true);
  m.runUntil(1);
  CHECK(m.walker(1)->block == Block::Move);
  CHECK_EQ(m.walker(1)->executed, 1u);
  CHECK_EQ(m.walker(1)->pendingSteps, 1u);
  Diagnostic error;
  REQUIRE(m.queueEdit(2, 1, "@", 3, error).has_value());
  m.runUntil(4);
  CHECK_EQ(m.walker(1)->x, 2);
  CHECK_EQ(m.walker(1)->executed, 2u);  // the 7 once, then the @
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{7});
}
TEST(vm, obstacles_turn_clockwise_and_keep_heading) {
  Machine m = machine("walker A 0 0 E RELATIVE", ". [black].\n. .\n");
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->dir, 1);  // south-east is free
  CHECK_EQ(m.walker(1)->x, 1);
  CHECK_EQ(m.walker(1)->y, 1);
  CHECK_EQ(m.walker(1)->u, 1);
  CHECK_EQ(m.walker(1)->z, -1);
}
TEST(vm, skip_lands_twice) {
  Machine m = machine("walker A 0 0 E RELATIVE", "# @ 5 @");
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->x, 2);
  CHECK_EQ(m.walker(1)->u, 2);
  CHECK_EQ(m.walker(1)->visits.at(1), 1u);
  CHECK_EQ(m.walker(1)->executed, 1u);
}
TEST(vm, skip_retains_outstanding_steps) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE\nboundary wall", "# . [black].\n@ [black]. [black].\n");
  m.runUntil(1);
  // After one step east, only the way back and the cell below the start are open.
  CHECK(m.walker(1)->status == Status::Ended || m.walker(1)->pendingSteps <= 1);
}
TEST(vm, jump_ignores_relative_pitch) {
  Machine m = machine("walker A 0 0 E RELATIVE", "5 0 J . . @");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->x, 5);
  CHECK_EQ(m.walker(1)->u, 2);
  Machine wall = machine("walker A 0 0 E FREE\nboundary wall", "9 0 J");
  wall.runUntil(1);
  CHECK(wall.walker(1)->status == Status::Faulted);
  CHECK(saw(wall.drainDiagnostics(), Code::BAD_JUMP));
  Machine black = machine("walker A 0 0 E FREE", "3 0 J [black].");
  black.runUntil(1);
  CHECK(saw(black.drainDiagnostics(), Code::BAD_JUMP));
}
TEST(vm, branches) {
  for (const auto& [row, dir] : std::vector<std::pair<std::string, int>>{{"0 _ .", 0}, {"1 _ .", 4}, {"0 | .", 2}, {"1 | .", 6}, {"0 BR(NE,SW) .", 7}, {"1 BR(NE,SW) .", 3}}) {
    Machine m = machine("walker A 0 0 E FREE", row);
    m.stepInstruction();
    m.stepInstruction();
    CHECK_EQ(m.walker(1)->dir, dir);
  }
}
TEST(vm, turns_and_random_heading) {
  for (const auto& [op, dir] : std::vector<std::pair<std::string, int>>{{"R", 2}, {"L", 6}, {"U", 4}, {"?", static_cast<int>(270369u % 8)}}) {
    Machine m = machine("walker A 0 0 E FREE", op);
    m.stepInstruction();
    CHECK_EQ(m.walker(1)->dir, dir);
  }
}
TEST(vm, binary_glyphs) {
  const std::pair<const char*, int32_t> cases[] = {{"+", 9}, {"-", 5}, {"*", 14}, {"D", 3}, {"%", 1}, {"&", 2}, {"O", 7}, {"X", 5}, {"=", 0}, {"G", 1}};
  for (const auto& [op, want] : cases) {
    Machine m = machine("walker A 0 0 E FREE", std::string("7 2 ") + op + " @");
    m.runUntil(1);
    CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{want});
  }
  Machine m = machine("walker A 0 0 E FREE", "5 ~ 0 ! 1 2 S : $ @");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{-6, 1, 2, 1}));
}
TEST(vm, underflow_warns_once_per_tick) {
  Machine m = machine("walker A 0 0 E FREE", "+ + $ @");
  m.runUntil(1);
  const auto d = m.drainDiagnostics();
  REQUIRE(d.size() == 1);
  CHECK(d[0].code == Code::UNDERFLOW_STACK);
  CHECK_EQ(std::string(codeName(d[0].code)), std::string("UNDERFLOW"));
}
TEST(vm, stack_overflow_faults_one_walker) {
  Machine m = machine("walker A 0 0 E FREE\nwalker B 0 1 E FREE", "1 1\nWAIT(1) @\n");
  m.runUntil(5);
  CHECK(m.walker(1)->status == Status::Faulted);
  CHECK(m.walker(2)->status == Status::Ended);
  CHECK(saw(m.drainDiagnostics(), Code::STACK_OVERFLOW));
}
TEST(vm, registers_and_trace) {
  Machine m = machine("walker A 0 0 E FREE", "STORE(3,40+2) TRACE(r3) {r3} STORE(16,1)");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->registers[3], 42);
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{42});
  CHECK(saw(m.drainDiagnostics(), Code::BAD_REGISTER));
}
TEST(vm, expression_names) {
  Machine m = machine("origin 1 0\nwalker A 0 0 E ABSOLUTE",
                      "[3.1,-7]{h*100+b*10+v} {W*10+H} {x*10+y} {k} {f*10+o} {s} {cell(0,0)} {hue(0,0)*10+light(0,0)} {op(9,0)} @");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{303, 101, 20, 1, 30, 5, -7, 31, 9}));
}
TEST(vm, cell_access) {
  Machine n = machine("walker A 0 0 E FREE", "0 1 9 p 0 1 g @\n[2.1]. . . . . . . .\n");
  n.runUntil(1);
  CHECK_EQ(n.walker(1)->stack, std::vector<int32_t>{9});
  CHECK_EQ(n.state().grid.at(0, 1).value, 9);
  CHECK_EQ(n.state().grid.at(0, 1).colour, chromatic(2, 1));
}
TEST(vm, cell_colour_opcode_and_erase) {
  Machine m = machine("walker A 0 0 E FREE", "0 1 {-1} h 1 1 5 l 2 1 {op(8,0)} i 3 1 e @\n. [4.2]. . [1.1,5]> . . . . . . . . . . . .\n");
  m.runUntil(1);
  CHECK(m.walker(1)->status == Status::Ended);
  CHECK_EQ(m.state().grid.at(0, 1).colour, chromatic(11, 0));
  CHECK_EQ(m.state().grid.at(1, 1).colour, chromatic(4, 2));
  CHECK_EQ(m.state().grid.at(2, 1).opcode, m.state().grid.at(8, 0).opcode);
  CHECK(m.state().grid.at(3, 1) == Cell{});
}
TEST(vm, invalid_writes_fault_without_effect) {
  for (const std::string code : {"0 1 1 p", "0 1 1 h", "0 1 1 l", "0 1 1 i", "1 1 {99999} i", "1 1 {op(0,2)} i"}) {
    Machine m = machine("walker A 0 0 E FREE", code + "\n[white]. . . .\nWAIT(1) . . .\n");
    m.runUntil(1);
    CHECK(m.walker(1)->status == Status::Faulted);
    CHECK(m.state().grid.cells() == m.program().grid.cells());
  }
}
TEST(vm, copy_move_swap_cells) {
  Machine c = machine("walker A 0 0 E FREE", "0 1 1 1 c @\n[1.1,5]> [2.2,6]< . . . .\n");
  c.runUntil(1);
  CHECK(c.state().grid.at(1, 1) == c.state().grid.at(0, 1));
  Machine m = machine("walker A 0 0 E FREE", "0 1 1 1 m @\n[1.1,5]> [2.2,6]< . . . .\n");
  m.runUntil(1);
  CHECK(m.state().grid.at(0, 1) == Cell{});
  CHECK_EQ(m.state().grid.at(1, 1).value, 5);
  Machine w = machine("walker A 0 0 E FREE", "0 1 1 1 w @\n[1.1,5]> [2.2,6]< . . . .\n");
  w.runUntil(1);
  CHECK_EQ(w.state().grid.at(0, 1).value, 6);
  CHECK_EQ(w.state().grid.at(1, 1).value, 5);
}
TEST(vm, wall_reads_warn_and_writes_fault) {
  Machine r = machine("walker A 0 0 E FREE\nboundary wall", "{cell(-1,0)} {op(9,9)} 0 9 g @");
  r.runUntil(1);
  CHECK_EQ(r.walker(1)->stack, (std::vector<int32_t>{0, 0, 0}));
  CHECK(saw(r.drainDiagnostics(), Code::BOUNDS));
  Machine w = machine("walker A 0 0 E FREE\nboundary wall", "0 9 1 p @");
  w.runUntil(1);
  CHECK(saw(w.drainDiagnostics(), Code::BAD_WRITE));
}
TEST(vm, H03_drift_fixture) {
  Machine m(build(readAll(HELIX_SOURCE_DIR "/examples/drift.hlx")));
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->x, 1);
  CHECK_EQ(m.walker(1)->u, 1);
  for (int i = 0; i < 11; ++i) m.stepInstruction();
  CHECK_EQ(m.state().tick, 1u);
  CHECK_EQ(m.walker(1)->x, 0);
  CHECK_EQ(m.walker(1)->u, 12);  // before fetching WAIT again
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->x, 1);
  CHECK_EQ(m.walker(1)->u, 13);  // after that WAIT
  for (int i = 0; i < 11; ++i) m.stepInstruction();
  CHECK_EQ(m.walker(1)->x, 0);
  CHECK_EQ(m.walker(1)->u, 24);  // before the third WAIT
  CHECK_EQ(m.walker(1)->u / 12, 2);
}
TEST(vm, orientation_and_anchor) {
  Machine m = machine("walker A 0 0 E RELATIVE", "ANCHOR INV . FIFTH(5) OCT(2) RETURN @");
  m.stepInstruction();  // anchor at 0, then u=1
  m.stepInstruction();  // INV, moves with the new orientation: u=0
  CHECK_EQ(m.walker(1)->u, 0);
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->u, -1);
  m.stepInstruction();  // -5, then -1
  CHECK_EQ(m.walker(1)->u, -7);
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->z, 2);
  m.stepInstruction();  // restores F=0,O=0,+1 and then moves east
  CHECK_EQ(m.walker(1)->u, 1);
  CHECK_EQ(m.walker(1)->z, 0);
  CHECK_EQ(m.walker(1)->orientation, 1);
}
TEST(vm, root_solves_for_offsets_in_absolute_mode) {
  Machine m = machine("origin 2 5\nwalker A 0 0 E ABSOLUTE", "ROOT @");
  m.stepInstruction();
  CHECK_EQ(m.pitch(*m.walker(1)), (std::pair<int64_t, int64_t>{1, 0}));
}
TEST(vm, pitch_overflow_faults_before_mutation) {
  Machine m = machine("walker A 0 0 E FREE", "FIFTH(10000000) FIFTH(1) @");
  m.runUntil(1);
  CHECK(m.walker(1)->status == Status::Faulted);
  CHECK_EQ(m.walker(1)->u, 10000000);
  CHECK(saw(m.drainDiagnostics(), Code::PITCH_RANGE));
}
TEST(vm, S02_instruction_limit) {
  Machine m = machine("walker A 0 0 E FREE", ".");
  CHECK(m.runUntil(1) == StopReason::Halted);
  CHECK(m.state().halt == Halt::Limit);
  CHECK_EQ(m.state().totals.instructions, 4096u);
  CHECK(saw(m.drainDiagnostics(), Code::LIMIT_INSTRUCTIONS));
  const auto e = m.drainEvents();
  REQUIRE(e.size() == 1);
  CHECK(e[0].op == EventOp::Cleanup);
}
TEST(vm, every_opcode_executes) {
  // Each table entry runs once with plausible operands. None may be missing an implementation.
  const std::map<std::string, std::string> args = {
      {"p", "position"}, {"i", "glass"}, {"b", "one"}, {"d", "S"}};
  const std::map<std::string, std::string> special = {
      {"JOIN", "JOIN(2)"}, {"KILL", "KILL(2)"}, {"MERGE", "MERGE(2)"}, {"DISTANCE", "DISTANCE(2)"}, {"INTERLEAVE", "INTERLEAVE(0,1,1,1,1,1,0)"}};
  for (const auto& info : opcodeTable()) {
    std::string cell(info.spelling);
    std::string sig(info.signature);
    if (!sig.empty() && sig[0] == '?') sig.erase(0, 1);
    if (special.contains(cell)) cell = special.at(cell);
    else if (info.id == static_cast<uint16_t>(Op::Expr)) cell = "{1}";
    else if (!sig.empty()) {
      cell += "(";
      for (size_t i = 0; i < sig.size(); ++i) cell += (i ? "," : "") + (sig[i] == 'e' ? std::string("1") : args.at(std::string(1, sig[i])));
      cell += ")";
    }
    Machine m = machine("barrier one 1\n" + std::string(kInstruments) + "walker A 0 0 E FREE glass\nwalker B 0 1 E FREE",
                        cell + " @ @\nWAIT(1) @ @\n@ @ @\n");
    m.stepInstruction();
    const bool faulted = m.walker(1)->status == Status::Faulted;
    if (faulted) std::printf("    %s faulted: %s\n", cell.c_str(), describe(m.drainDiagnostics().back()).c_str());
    CHECK(!faulted || info.spelling == "i");  // opcode 0 at an empty stack is fine, i pops zeros
    CHECK(!saw(m.drainDiagnostics(), Code::BAD_OPCODE));
  }
}

TEST(vm, random_draws_from_the_walker) {
  // Same generator as `?`, one draw per call, none for an empty range or an untaken branch.
  Machine m = machine("seed 1\nwalker A 0 0 E FREE", "{rand(100)} {rand(0)} {0?rand(9):4} {rand(-3)} {rand(100)} @\n");
  while (m.stepInstruction()) {}
  uint32_t s = seedFor(1, 1);
  const auto first = static_cast<int32_t>(xorshift32(s) % 100), last = static_cast<int32_t>(xorshift32(s) % 100);
  CHECK(m.walker(1)->stack == (std::vector<int32_t>{first, 0, 4, 0, last}));
  CHECK_EQ(m.walker(1)->prng, s);
  // Every value is reachable and in range.
  Machine many = machine("seed 7\nwalker A 0 0 E FREE", "WAIT(1) {rand(5)}\n");
  many.runUntil(500);
  std::array<int, 5> seen{};
  for (int32_t v : many.walker(1)->stack) { REQUIRE(v >= 0 && v < 5); ++seen[static_cast<size_t>(v)]; }
  for (int n : seen) CHECK(n > 50);
}

TEST(vm, debugger_never_draws) {
  Machine m = machine("walker A 0 0 E FREE", "{rand(1000)} @\n");
  const uint32_t before = m.walker(1)->prng;
  const int32_t seen = m.evaluate(compileExpr("rand(1000)").result->code, *m.walker(1));
  CHECK_EQ(m.walker(1)->prng, before);
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->stack.back(), seen);
}

TEST(vm, beat_follows_ppqn) {
  Machine m = machine("ppqn 480\nwalker A 0 0 E FREE", "{beat} {beat/4*3} WAIT(beat/2) @\n");
  m.runUntil(240);
  CHECK(m.walker(1)->stack == (std::vector<int32_t>{480, 360}));
  CHECK_EQ(m.walker(1)->wake, uint64_t{240});
}

TEST(vm, let_is_evaluated_at_each_use) {
  Machine m = machine("seed 3\nlet roll rand(1000)\nlet tune seq(s,5,7,9)\nwalker A 0 0 E FREE", "{roll} {roll} {tune} WAIT(1) {tune} {pick(1,2,3)} @\n");
  m.runUntil(5);
  uint32_t s = seedFor(3, 1);
  const auto first = static_cast<int32_t>(xorshift32(s) % 1000), second = static_cast<int32_t>(xorshift32(s) % 1000);
  const auto chosen = static_cast<int32_t>(xorshift32(s) % 3) + 1;
  CHECK(m.walker(1)->stack == (std::vector<int32_t>{first, second, 9, 7, chosen}));
}

TEST(vm, if_skips_the_next_cell) {
  Machine m = machine("walker A 0 0 E RELATIVE", "IF(0) 1 IF(-3) 2 IF(s==4) 3 IF(n) @ {x} @\n");
  while (m.stepInstruction()) {}
  // 1 is skipped, 2 runs, the fifth instruction sees s = 3 and skips, the last skips the stop.
  CHECK(m.walker(1)->stack == (std::vector<int32_t>{2, 8}));
  CHECK_EQ(m.walker(1)->x, 9);
  CHECK_EQ(m.walker(1)->u, 9);  // skipped cells still count as steps
}
