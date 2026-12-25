#include <random>

#include "../support.hpp"

using namespace support;

namespace {
// Runs one instruction from a separate last row and returns the resulting grid values.
Machine applyTo(const std::string& instruction, const std::string& rows, const std::string& decl = "") {
  const auto count = std::count(rows.begin(), rows.end(), '\n');
  const std::string first = rows.substr(0, rows.find('\n'));
  int width = 0;
  bool inside = false;
  for (char c : first) { const bool b = c == ' '; if (!b && !inside) ++width; inside = !b; }
  std::string last = instruction;
  for (int i = 1; i < width; ++i) last += " @";
  Machine m = machine(decl + "walker A 0 " + std::to_string(count) + " E FREE", rows + last + "\n");
  m.runUntil(1);
  return m;
}
std::vector<int32_t> row(const Machine& m, int y, int n) {
  std::vector<int32_t> v;
  for (int x = 0; x < n; ++x) v.push_back(m.state().grid.at(x, y).value);
  return v;
}
const std::string kLine = "[grey,1]. [grey,2]. [grey,3]. [grey,4].\n";
}  // namespace

TEST(transform, G01_overlapping_move) {
  CHECK_EQ(row(applyTo("MOVE(0,0,3,1,1,0)", kLine), 0, 4), (std::vector<int32_t>{0, 1, 2, 3}));
  CHECK_EQ(row(applyTo("COPY(0,0,3,1,1,0)", kLine), 0, 4), (std::vector<int32_t>{1, 1, 2, 3}));
}
TEST(transform, G02_inverse_properties) {
  const std::string square = "[1.0,1]> [2.1,2]/ [3.2,3]R\n[4.0,4]BR(NE,S) [5.1,5]_ [6.2,6]\\\n[7.0,7]\xE2\x86\x98 [8.1,8]| [9.2,9]PLAY(x+1)\n";
  for (const std::string op : {"ROTATE(0,0,3,3,1)", "MIRRORX(0,0,3,3)", "MIRRORY(0,0,3,3)", "TRANSPOSE(0,0,3,3)"}) {
    Machine once = applyTo(op, square);
    CHECK(once.walker(1)->status == Status::Ended);
    CHECK(once.state().grid.at(0, 0) != once.program().grid.at(0, 0));
    const int times = op[0] == 'R' ? 4 : 2;
    std::string code = op;
    for (int i = 1; i < times; ++i) code += " " + op;
    // The program row needs room for four instructions, so pad the square to five columns.
    std::string padded;
    std::istringstream in(square);
    for (std::string l; std::getline(in, l);) padded += l + " . .\n";
    for (int i = times; i < 5; ++i) code += " @";
    Machine m = machine("walker A 0 3 E FREE", padded + code + "\n");
    m.runUntil(1);
    CHECK(m.walker(1)->status == Status::Ended);
    CHECK(m.state().grid.cells() == m.program().grid.cells());
  }
}
TEST(transform, direction_glyphs_follow_geometry) {
  // A walker entering a rotated path must trace the rotated route.
  Machine m = applyTo("ROTATE(0,0,2,2,1)", "> /\nL BR(E,N)\n");
  const auto& g = m.state().grid;
  CHECK_EQ(m.spell(g.at(1, 0)), std::string("v"));
  CHECK_EQ(m.spell(g.at(1, 1)), std::string("\\"));
  CHECK_EQ(m.spell(g.at(0, 0)), std::string("L"));
  CHECK_EQ(m.spell(g.at(0, 1)), std::string("BR(S,E)"));
  Machine n = applyTo("MIRRORX(0,0,2,1)", "_ R\n");
  CHECK_EQ(n.spell(n.state().grid.at(1, 0)), std::string("BR(W,E)"));
  CHECK_EQ(n.spell(n.state().grid.at(0, 0)), std::string("L"));
  Machine t = applyTo("TRANSPOSE(0,0,3,1)", "_ / R\n. . .\n. . .\n");
  CHECK_EQ(t.state().grid.at(0, 0).opcode, static_cast<uint16_t>(Op::BranchVertical));
  CHECK_EQ(t.spell(t.state().grid.at(0, 1)), std::string("/"));
  CHECK_EQ(t.spell(t.state().grid.at(0, 2)), std::string("L"));
}
TEST(transform, rectangular_rotation) {
  const std::string rows = "[grey,1]. [grey,2]. [grey,3]. .\n[grey,4]. [grey,5]. [grey,6]. .\n. . . .\n";
  Machine m = applyTo("ROTATE(0,0,3,2,1)", rows);
  CHECK_EQ(row(m, 0, 4), (std::vector<int32_t>{4, 1, 0, 0}));
  CHECK_EQ(row(m, 1, 4), (std::vector<int32_t>{5, 2, 0, 0}));
  CHECK_EQ(row(m, 2, 4), (std::vector<int32_t>{6, 3, 0, 0}));
  Machine back = applyTo("ROTATE(0,0,3,2,-2)", rows);
  CHECK_EQ(row(back, 0, 3), (std::vector<int32_t>{6, 5, 4}));
}
TEST(transform, G03_bad_footprints_leave_no_trace) {
  for (const std::string op : {"ROTATE(0,0,4,1,1)", "TRANSPOSE(0,0,4,1)", "COPY(0,0,3,1,2,0)", "MOVE(0,0,2,1,0,-1)", "MIRRORX(0,0,0,1)", "MIRRORX(3,0,2,1)",
                               "TILE(0,0,1,1,0,0,5,1)", "INTERLEAVE(0,0,3,1,1,0,0)", "INTERLEAVE(0,0,1,1,1,0,2)", "ROLLX(0,0,0x7fffffff,0x7fffffff,1)", "XOR(0,0,2,1,3,0)"}) {
    Machine m = applyTo(op, kLine);
    CHECK(m.walker(1)->status == Status::Faulted);
    CHECK(m.state().grid.cells() == m.program().grid.cells());
  }
}
TEST(transform, roll_tile_interleave_xor) {
  CHECK_EQ(row(applyTo("ROLLX(0,0,4,1,1)", kLine), 0, 4), (std::vector<int32_t>{4, 1, 2, 3}));
  CHECK_EQ(row(applyTo("ROLLX(0,0,4,1,-5)", kLine), 0, 4), (std::vector<int32_t>{2, 3, 4, 1}));
  CHECK_EQ(row(applyTo("TILE(0,0,2,1,0,1,4,1)", kLine + ". . . .\n"), 1, 4), (std::vector<int32_t>{1, 2, 1, 2}));
  CHECK_EQ(row(applyTo("INTERLEAVE(0,0,2,1,2,0,0)", kLine), 0, 4), (std::vector<int32_t>{1, 3, 2, 4}));
  Machine rows = applyTo("INTERLEAVE(0,0,2,1,2,0,1)", kLine + ". . . .\n");
  CHECK_EQ(row(rows, 0, 2), (std::vector<int32_t>{1, 2}));
  CHECK_EQ(row(rows, 1, 2), (std::vector<int32_t>{3, 4}));
  CHECK_EQ(row(applyTo("XOR(0,0,2,1,2,0)", kLine), 0, 4), (std::vector<int32_t>{1, 2, 2, 6}));
}
TEST(transform, shuffle_is_the_documented_fisher_yates) {
  std::vector<int32_t> want{1, 2, 3, 4};
  uint32_t s = 1;
  for (uint32_t i = 3; i >= 1; --i) std::swap(want[i], want[xorshift32(s) % (i + 1)]);
  CHECK_EQ(row(applyTo("SHUFFLE(0,0,4,1)", kLine), 0, 4), want);
}
TEST(transform, invert_and_flood) {
  Machine m = applyTo("INVERT(0,0,3,1)", "[0.0,9]> [white]. .\n");
  CHECK_EQ(m.state().grid.at(0, 0).colour, chromatic(11, 2));
  CHECK_EQ(m.state().grid.at(0, 0).value, 9);
  CHECK_EQ(m.state().grid.at(1, 0).colour, kWhite);
  CHECK_EQ(m.state().grid.at(2, 0).colour, kGrey);
  Machine f = applyTo("FLOOD(0,0,14,-1)", "[1.0,5]> [1.0]. [2.0].\n[2.0]. [1.0]. [1.0].\n");
  const uint8_t t = chromatic(2, 2);
  CHECK(f.state().grid.at(0, 0).colour == t && f.state().grid.at(1, 0).colour == t && f.state().grid.at(2, 1).colour == t);
  CHECK(f.state().grid.at(2, 0).colour == chromatic(2, 0) && f.state().grid.at(0, 1).colour == chromatic(2, 0));
  CHECK_EQ(f.state().grid.at(0, 0).value, 5);
}
TEST(transform, erode_and_dilate) {
  const std::string solid = "[1.0]. [1.0]. [1.0].\n[1.0]. [1.0,8]. [1.0].\n[1.0]. [1.0]. [1.0].\n";
  Machine e = applyTo("ERODE(0,0,3,3)", solid);
  int left = 0;
  for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) left += isChromatic(e.state().grid.at(x, y).colour);
  CHECK_EQ(left, 1);
  CHECK_EQ(e.state().grid.at(1, 1).value, 8);
  Machine d = applyTo("DILATE(0,0,3,3)", ". [5.0,5]. .\n[black]. . [6.0,6].\n. [white]. .\n");
  CHECK_EQ(d.state().grid.at(1, 1).value, 5);   // north beats east
  CHECK_EQ(d.state().grid.at(2, 0).value, 6);   // north absent, east absent, south wins over west
  CHECK_EQ(d.state().grid.at(2, 2).value, 6);
  CHECK_EQ(d.state().grid.at(0, 1).colour, kBlack);
  CHECK_EQ(d.state().grid.at(0, 2).colour, kGrey);
}
TEST(transform, work_limit_is_checked_before_mutation) {
  std::string rows;
  for (int y = 0; y < 256; ++y) {
    for (int x = 0; x < 256; ++x) rows += y == 0 && x == 0 ? "MIRRORX(0,1,256,255) " : y == 0 ? ". " : "[grey,1]. ";
    rows += "\n";
  }
  Machine m(build("helix 0.1\nsize 256 256\nwalker A 0 0 E FREE\ngrid {\n" + rows + "}\n"));
  // 255*256*2 visits per pass allows 32 passes in a tick. The walker loops along row 0.
  m.runUntil(1);
  CHECK(m.state().halt == Halt::Limit);
  CHECK(m.state().cellVisits <= kMaxCellVisits);
  const auto d = m.drainDiagnostics();
  CHECK(saw(d, Code::LIMIT_CELLS) || saw(d, Code::LIMIT_INSTRUCTIONS));
}
TEST(transform, random_programs_keep_cell_invariants) {
  std::mt19937 rng(3);
  static const char* ops[] = {"COPY", "MOVE", "ROTATE", "MIRRORX", "MIRRORY", "TRANSPOSE", "ROLLX", "ROLLY", "TILE", "INTERLEAVE", "SHUFFLE", "XOR", "INVERT", "FLOOD", "ERODE", "DILATE"};
  static const int extra[] = {2, 2, 1, 0, 0, 0, 1, 1, 4, 3, 0, 2, 0, 0, 0, 0};
  static const char* fill[] = {".", "[white].", "[1.1,4]>", "[2.0]_", "[3.2,-1]BR(N,SE)", "R", "[grey,7]{x+1}", "[1.1]/"};
  for (int i = 0; i < 1500; ++i) {
    std::string rows;
    for (int y = 0; y < 5; ++y) {
      for (int x = 0; x < 6; ++x) rows += std::string(fill[rng() % 8]) + " ";
      rows += "\n";
    }
    const unsigned k = rng() % 16;
    std::string code = std::string(ops[k]) + "(" + std::to_string(rng() % 4) + "," + std::to_string(rng() % 4) + "," + std::to_string(rng() % 4) + "," + std::to_string(rng() % 4);
    for (int e = 0; e < extra[k]; ++e) code += "," + std::to_string(rng() % 4);
    Machine m = applyTo(code + ")", rows);
    for (const Cell& c : m.state().grid.cells()) CHECK(cellAllowed(c));
    if (m.walker(1)->status == Status::Faulted) CHECK(m.state().grid.cells() == m.program().grid.cells());
    // Whatever the transform produced must be expressible as source.
    const auto again = build(m.exportSource());
    CHECK_EQ(formatProgram(*again), m.exportSource());
  }
}
