#include <fstream>
#include <random>

#include "helix/tuning.hpp"
#include "../support.hpp"
#include "helix/text.hpp"

using namespace support;

namespace {
struct PlainEnv final : ExprEnv {
  int divisions = 0;
  int32_t name(ExprName) override { return 7; }
  int32_t reg(int32_t i) override { return i; }
  int32_t call(ExprCall, int32_t x, int32_t y) override { return x * 100 + y; }
  void divideByZero() override { ++divisions; }
  int32_t random(int32_t bound) override { return bound - 1; }
};
int32_t eval(std::string_view text, int* divisions = nullptr) {
  const auto c = compileExpr(text);
  if (!c.result) std::printf("    expr '%s': %s\n", std::string(text).c_str(), c.error.message.c_str());
  REQUIRE(c.result.has_value());
  PlainEnv env;
  const int32_t v = evalExpr(c.result->code, env);
  if (divisions != nullptr) *divisions = env.divisions;
  // The canonical spelling must mean the same thing and be a fixed point.
  const auto again = compileExpr(c.result->text);
  REQUIRE(again.result.has_value());
  CHECK_EQ(again.result->text, c.result->text);
  PlainEnv env2;
  CHECK_EQ(evalExpr(again.result->code, env2), v);
  return v;
}
Code exprError(std::string_view text) {
  const auto c = compileExpr(text);
  REQUIRE(!c.result.has_value());
  return c.error.code;
}
const std::string kFixture =
    "helix 0.1\nsize 6 4\nwalker A 0 0 E FREE\ngrid {\n  > 2 3 + : v\n  . . . . . *\n  . . . . . v\n  @ . . . . <\n}\n";
}  // namespace

TEST(expr, A01_arithmetic) {
  CHECK_EQ(eval("0x7fffffff+1"), INT32_MIN);
  CHECK_EQ(eval("-7/3"), -2);
  CHECK_EQ(eval("-7%3"), -1);
  CHECK_EQ(eval("-2>>1"), -1);
  CHECK_EQ(eval("1<<33"), 2);
  CHECK_EQ(eval("0x80000000/-1"), INT32_MIN);
  CHECK_EQ(eval("0x80000000%-1"), 0);
  CHECK_EQ(eval("0xffffffff"), -1);
  CHECK_EQ(eval("4294967295"), -1);
  CHECK_EQ(eval("0x80000000>>31"), -1);
  CHECK_EQ(eval("65536*65536+5"), 5);
}
TEST(expr, A02_short_circuit) {
  int divisions = -1;
  CHECK_EQ(eval("0 && (1/0)", &divisions), 0);
  CHECK_EQ(divisions, 0);
  CHECK_EQ(eval("1%0", &divisions), 0);
  CHECK_EQ(divisions, 1);
  CHECK_EQ(eval("5 || 1/0", &divisions), 1);
  CHECK_EQ(divisions, 0);
  CHECK_EQ(eval("1 ? 9 : 1/0", &divisions), 9);
  CHECK_EQ(divisions, 0);
}
TEST(expr, precedence) {
  CHECK_EQ(eval("1+2*3"), 7);
  CHECK_EQ(eval("(1+2)*3"), 9);
  CHECK_EQ(eval("10-4-3"), 3);
  CHECK_EQ(eval("10-(4-3)"), 9);
  CHECK_EQ(eval("1|2^3&4"), (1 | (2 ^ (3 & 4))));
  CHECK_EQ(eval("1<<2+1"), 8);
  CHECK_EQ(eval("1<2==1"), 1);
  CHECK_EQ(eval("0?1:0?2:3"), 3);
  CHECK_EQ(eval("1?2:3?4:5"), 2);
  CHECK_EQ(eval("(1?0:3)?4:5"), 5);
  CHECK_EQ(eval("0||0&&1"), 0);
  CHECK_EQ(eval("2&&3"), 1);
  CHECK_EQ(eval("0||7"), 1);
  CHECK_EQ(eval("- -5"), 5);
  CHECK_EQ(eval("1- -5"), 6);
  CHECK_EQ(eval("!~-1"), 1);
  CHECK_EQ(eval("+3"), 3);
  CHECK_EQ(eval("cell(1+1, 3)"), 203);
  CHECK_EQ(eval("r15+x"), 22);
  CHECK_EQ(eval("7>=7&&3!=4"), 1);
}
TEST(expr, errors) {
  for (const char* bad : {"", "1+", "(1", "1)", "1 2", "a=1", "1..2", "0x", "12ab", "$", "1?2", "4294967296", "0x100000000"})
    CHECK_EQ(exprError(bad), Code::SYNTAX);
  for (const char* bad : {"foo", "r16", "r01", "foo(1,2)", "t2"}) CHECK_EQ(exprError(bad), Code::UNKNOWN_NAME);
  CHECK_EQ(exprError("cell(1)"), Code::ARITY);
  CHECK_EQ(exprError("cell(1,2,3)"), Code::ARITY);
}
TEST(expr, limits) {
  CHECK(compileExpr(std::string(64, '(') + "1" + std::string(64, ')')).result.has_value());
  CHECK_EQ(exprError(std::string(65, '(') + "1" + std::string(65, ')')), Code::EXPR_LIMIT);
  CHECK_EQ(exprError(std::string(100000, '(')), Code::EXPR_LIMIT);
  CHECK_EQ(exprError(std::string(100000, '-') + "1"), Code::EXPR_LIMIT);
  std::string wide = "1", over = "1";
  for (int i = 0; i < 127; ++i) wide += "+1";   // 128 pushes, 127 adds
  for (int i = 0; i < 128; ++i) over += "+1";   // 257 operations
  CHECK(compileExpr(wide).result.has_value());
  CHECK_EQ(exprError(over), Code::EXPR_LIMIT);
}
TEST(expr, functions) {
  CHECK_EQ(eval("min(3,-4)"), -4);
  CHECK_EQ(eval("max(3,min(9,5))*2"), 10);
  CHECK_EQ(eval("abs(-7)+abs(7)"), 14);
  CHECK_EQ(eval("abs(0x80000000)"), INT32_MIN);
  CHECK_EQ(eval("rand(6)"), 5);
  CHECK_EQ(eval("beat/7"), 1);
  CHECK_EQ(compileExpr(" max( 1 , (2) ) + ABS").error.code, Code::UNKNOWN_NAME);
  CHECK_EQ(compileExpr("max( 1 , (2+r1) )").result->text, std::string("max(1,2+r1)"));
  CHECK(exprError("min(1)") == Code::ARITY);
  CHECK(exprError("rand(1,2)") == Code::ARITY);
  CHECK(exprError("abs()") == Code::SYNTAX);
  CHECK(exprError("rand") == Code::UNKNOWN_NAME);
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Max, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Random, 0}}, false}));
}
TEST(expr, euclid) {
  const auto pattern = [](int hits, int steps) {
    std::string out;
    for (int i = 0; i < steps; ++i) out += eval("euclid(" + std::to_string(hits) + "," + std::to_string(steps) + "," + std::to_string(i) + ")") != 0 ? 'x' : '.';
    return out;
  };
  CHECK_EQ(pattern(3, 8), std::string("x..x..x."));
  CHECK_EQ(pattern(2, 5), std::string("x..x."));
  CHECK_EQ(pattern(4, 16), std::string("x...x...x...x..."));
  CHECK_EQ(pattern(0, 4), std::string("...."));
  CHECK_EQ(pattern(9, 4), std::string("xxxx"));
  for (int steps = 1; steps < 20; ++steps)
    for (int hits = 0; hits <= steps; ++hits) {
      const std::string p = pattern(hits, steps);
      CHECK_EQ(std::count(p.begin(), p.end(), 'x'), static_cast<std::ptrdiff_t>(hits));
    }
  CHECK_EQ(eval("euclid(3,8,11)"), 1);
  CHECK_EQ(eval("euclid(3,8,-2)"), 1);
  CHECK_EQ(eval("euclid(3,0,1)+euclid(-1,8,0)+euclid(3,-8,0)"), 0);
  CHECK_EQ(eval("euclid(0x7fffffff,0x7fffffff,0x7ffffffe)"), 1);
  CHECK(exprError("euclid(1,2)") == Code::ARITY);
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Euclid, 0}}, false}));
}
TEST(expr, chance_every_clamp) {
  CHECK_EQ(eval("every(4,0)+every(4,8)+every(4,-4)+every(1,7)"), 4);
  CHECK_EQ(eval("every(4,1)+every(4,7)+every(0,0)+every(-2,4)"), 0);
  CHECK_EQ(eval("every(1,-0x7fffffff-1)"), 1);
  CHECK_EQ(eval("clamp(5,0,3)"), 3);
  CHECK_EQ(eval("clamp(-5,0,3)"), 0);
  CHECK_EQ(eval("clamp(2,0,3)"), 2);
  CHECK_EQ(eval("clamp(2,9,3)"), 3);
  for (int i = 0; i < 50; ++i) {
    CHECK_EQ(eval("chance(0)+chance(-5)"), 0);
    CHECK_EQ(eval("chance(100)+chance(900)"), 2);
  }
  CHECK(exprError("chance(1,2)") == Code::ARITY);
  CHECK(exprError("every(1)") == Code::ARITY);
  CHECK(exprError("clamp(1,2)") == Code::ARITY);
  CHECK(!verifyExpr({{{ExprOpCode::Chance, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Every, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Clamp, 0}}, false}));
  CHECK(verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Clamp, 0}}, false}));
}
TEST(expr, bit_rot_lfsr) {
  CHECK_EQ(eval("bit(5,0)*100+bit(5,1)*10+bit(5,2)"), 101);
  CHECK_EQ(eval("bit(-1,31)+bit(-1,32)+bit(-1,-1)"), 1);
  CHECK_EQ(eval("rot(0x9,1,4)"), 0x3);
  CHECK_EQ(eval("rot(0x9,-1,4)"), 0xC);
  CHECK_EQ(eval("rot(0x9,5,4)"), 0x3);
  CHECK_EQ(eval("rot(0xF9,0,4)"), 0x9);
  CHECK_EQ(eval("rot(0x8001,1,16)"), 0x3);
  CHECK_EQ(eval("rot(-0x7fffffff-1,1,32)"), 1);
  CHECK_EQ(eval("rot(1,-1,99)"), -0x7fffffff - 1);
  CHECK_EQ(eval("rot(3,1,0)+rot(3,7,-4)"), 2);
  // Every width visits each value but 0 exactly once before it comes back.
  for (int width = 2; width <= 12; ++width) {
    std::vector<bool> seen(size_t{1} << width, false);
    int32_t v = 1;
    int count = 0;
    do {
      CHECK(v > 0 && v < (1 << width) && !seen[static_cast<size_t>(v)]);
      seen[static_cast<size_t>(v)] = true;
      v = eval("lfsr(" + std::to_string(v) + "," + std::to_string(width) + ")");
      ++count;
    } while (v != 1 && count < 5000);
    CHECK_EQ(count, (1 << width) - 1);
  }
  CHECK_EQ(eval("lfsr(1,4)"), 0xC);
  CHECK_EQ(eval("lfsr(0,4)"), eval("lfsr(1,4)"));
  CHECK_EQ(eval("lfsr(0x31,4)"), eval("lfsr(1,4)"));
  CHECK_EQ(eval("lfsr(1,1)"), eval("lfsr(1,2)"));
  CHECK_EQ(eval("lfsr(1,32)"), eval("lfsr(1,40)"));
  CHECK(eval("lfsr(-1,32)") != 0);
  CHECK(exprError("bit(1)") == Code::ARITY);
  CHECK(exprError("rot(1,2)") == Code::ARITY);
  CHECK(exprError("lfsr(1)") == Code::ARITY);
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Bit, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Rotate, 0}}, false}));
  CHECK(verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Lfsr, 0}}, false}));
}
TEST(expr, wrap_fold) {
  const auto run = [](const char* name, int count) {
    std::string out;
    for (int i = -2; i < count; ++i) out += std::to_string(eval(std::string(name) + "(" + std::to_string(i) + ",1,4)")) + " ";
    return out;
  };
  CHECK_EQ(run("wrap", 7), std::string("2 3 4 1 2 3 4 1 2 "));
  CHECK_EQ(run("fold", 9), std::string("4 3 2 1 2 3 4 3 2 1 2 "));
  CHECK_EQ(eval("wrap(7,5,5)+wrap(7,5,4)"), 10);
  CHECK_EQ(eval("fold(7,5,5)+fold(7,5,4)"), 10);
  CHECK_EQ(eval("wrap(-0x7fffffff-1,0x7ffffffe,0x7fffffff)"), 0x7ffffffe);
  CHECK_EQ(eval("fold(0x7fffffff,-0x7fffffff-1,0x7fffffff)"), 0x7fffffff);
  CHECK_EQ(eval("fold(-0x7fffffff-1,-0x7fffffff,0x7fffffff)"), -0x7fffffff + 1);
  CHECK(exprError("wrap(1,2)") == Code::ARITY);
  CHECK(exprError("fold(1,2,3,4)") == Code::ARITY);
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Fold, 0}}, false}));
  CHECK(verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Wrap, 0}}, false}));
}

TEST(expr, ramp_bounce) {
  const auto run = [](const std::string& call, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) out += std::to_string(eval(call + "(" + std::to_string(i) + ",4" + (call == "ramp" ? ",10,40)" : ")"))) + " ";
    return out;
  };
  CHECK_EQ(run("ramp", 6), std::string("10 20 30 40 10 20 "));
  CHECK_EQ(run("bounce", 8), std::string("0 1 2 3 2 1 0 1 "));
  CHECK_EQ(eval("ramp(-1,4,10,40)"), 40);
  CHECK_EQ(eval("ramp(1,3,9,0)"), 5);
  CHECK_EQ(eval("ramp(7,1,3,9)+ramp(7,0,3,9)+ramp(7,-2,3,9)"), 9);
  CHECK_EQ(eval("ramp(1,2,-0x7fffffff-1,0x7fffffff)"), 0x7fffffff);
  CHECK_EQ(eval("ramp(0x7fffffff,0x7fffffff,0,0x7fffffff)"), 0);
  CHECK_EQ(eval("bounce(-1,4)"), 1);
  CHECK_EQ(eval("bounce(5,2)"), 1);
  CHECK_EQ(eval("bounce(5,1)+bounce(5,0)+bounce(5,-3)"), 0);
  CHECK_EQ(eval("bounce(0x7fffffff,0x7fffffff)"), 0x7ffffffd);
  CHECK(exprError("ramp(1,2,3)") == Code::ARITY);
  CHECK(exprError("bounce(1)") == Code::ARITY);
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}, {ExprOpCode::Ramp, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Bounce, 0}}, false}));
}
TEST(expr, scale_steps) {
  // Semitones of step i. Pitch folds the fifths into one octave, so they count modulo 12.
  const auto semitones = [](int step, int mode) {
    const std::string args = "(" + std::to_string(step) + "," + std::to_string(mode) + ")";
    return ((eval("fifths" + args) * 7) % 12 + 12) % 12 + eval("octaves" + args) * 12;
  };
  // The real frequencies rise step by step through two octaves of a minor scale.
  double last = 0;
  for (int i = -7; i < 8; ++i) {
    const std::string args = "(" + std::to_string(i) + ",5)";
    const auto hz = frequency(440.0, eval("fifths" + args), eval("octaves" + args));
    REQUIRE(hz.has_value());
    CHECK(*hz > last);
    last = *hz;
  }
  CHECK_NEAR(*frequency(440.0, eval("fifths(7,5)"), eval("octaves(7,5)")), 880.0, 1e-9);
  const int major[7] = {0, 2, 4, 5, 7, 9, 11}, minor[7] = {0, 2, 3, 5, 7, 8, 10}, dorian[7] = {0, 2, 3, 5, 7, 9, 10};
  for (int i = -14; i < 21; ++i) {
    const int r = ((i % 7) + 7) % 7, q = (i - r) / 7;
    CHECK_EQ(semitones(i, 0), major[r] + 12 * q);
    CHECK_EQ(semitones(i, 5), minor[r] + 12 * q);
    CHECK_EQ(semitones(i, 1), dorian[r] + 12 * q);
    CHECK_EQ(semitones(i, 7), semitones(i, 0));
    CHECK_EQ(semitones(i, -2), semitones(i, 5));
  }
  for (int m = 0; m < 7; ++m) CHECK_EQ(eval("fifths(0," + std::to_string(m) + ")|octaves(0," + std::to_string(m) + ")"), 0);
  CHECK_EQ(eval("fifths(4,0)"), 1);
  CHECK_EQ(eval("octaves(7,0)"), 1);
  CHECK_EQ(eval("fifths(0x7fffffff,6)"), -5);  // step 1 of locrian is a semitone up
  CHECK(eval("octaves(-0x7fffffff-1,0)") < 0);
  CHECK(exprError("fifths(1)") == Code::ARITY);
  CHECK(exprError("octaves(1,2,3)") == Code::ARITY);
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::ScaleFifths, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::ScaleOctaves, 0}}, false}));
}
TEST(source, lets_can_be_written_out) {
  const auto c = compile("helix 0.1\nsize 3 1\nwalker A 0 0 E FREE\nlet one 1 + 2\nlet two one*r1\ngrid {\n  WAIT(two+(1)) {one} WAIT(4)\n}\n");
  REQUIRE(c.program != nullptr);
  CHECK_EQ(c.program->lets[1].text, std::string("one*r1"));
  CHECK_EQ(c.program->lets[1].expanded, std::string("(1+2)*r1"));
  const auto tuple = [&](int x) { return c.program->pool[c.program->grid.at(x, 0).operand]; };
  CHECK_EQ(tuple(0).text, std::string("WAIT(two+1)"));
  CHECK_EQ(tuple(0).meaning(), std::string("WAIT((1+2)*r1+1)"));
  CHECK_EQ(tuple(1).meaning(), std::string("{1+2}"));
  CHECK(tuple(2).expanded.empty());
  // Written out, it compiles to the same code.
  const auto again = compileCell(*c.program, tuple(0).meaning());
  REQUIRE(again.ok && again.tuple.has_value());
  const auto x = again.tuple->args[0].expr.ops, y = tuple(0).args[0].expr.ops;
  REQUIRE(x.size() == y.size());
  for (size_t i = 0; i < x.size(); ++i) CHECK(x[i].op == y[i].op && x[i].arg == y[i].arg);
}
TEST(source, lets_with_arguments) {
  const std::string head = "helix 0.1\nsize 4 1\nwalker A 0 0 E FREE\n";
  const auto c = compile(head + "let base 3\nlet twice(val) val*2+base\nlet mix(lhs,rhs) twice(lhs)-rhs*rhs\nlet pos(val) val<0?0-val:val\n"
                                "grid {\n  WAIT(twice(4)) WAIT(mix(r1+1,2)) {pos(1-5)} {twice(twice(1))}\n}\n");
  REQUIRE(c.program != nullptr);
  const auto tuple = [&](int x) { return c.program->pool[c.program->grid.at(x, 0).operand]; };
  CHECK_EQ(c.program->lets[1].text, std::string("val*2+base"));
  CHECK_EQ(c.program->lets[1].expanded, std::string("val*2+3"));
  CHECK_EQ(c.program->lets[2].expanded, std::string("lhs*2+3-rhs*rhs"));
  CHECK_EQ(tuple(0).text, std::string("WAIT(twice(4))"));
  CHECK_EQ(tuple(0).meaning(), std::string("WAIT(4*2+3)"));
  CHECK_EQ(tuple(1).text, std::string("WAIT(mix(r1+1,2))"));
  CHECK_EQ(tuple(1).meaning(), std::string("WAIT((r1+1)*2+3-2*2)"));
  CHECK_EQ(tuple(2).meaning(), std::string("{1-5<0?0-(1-5):1-5}"));
  CHECK_EQ(tuple(3).meaning(), std::string("{(1*2+3)*2+3}"));
  PlainEnv env;
  CHECK_EQ(evalExpr(tuple(0).args[0].expr, env), 11);
  CHECK_EQ(evalExpr(tuple(2).args[0].expr, env), 4);
  CHECK_EQ(evalExpr(tuple(3).args[0].expr, env), 13);
  // Written out, each compiles to the same code, and the source survives a round trip.
  for (int x = 0; x < 4; ++x) {
    const auto again = compileCell(*c.program, tuple(x).meaning());
    REQUIRE(again.ok && again.tuple.has_value());
    const auto a = again.tuple->args[0].expr.ops, b = tuple(x).args[0].expr.ops;
    REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i) CHECK(a[i].op == b[i].op && a[i].arg == b[i].arg);
  }
  const std::string written = formatProgram(*c.program);
  CHECK(written.find("let mix(lhs,rhs) twice(lhs)-rhs*rhs") != std::string::npos);
  const auto back = compile(written);
  REQUIRE(back.program != nullptr);
  CHECK_EQ(formatProgram(*back.program), written);

  const auto bad = [&](const std::string& lets, const std::string& cell = "WAIT(1)") {
    const auto r = compile(head + lets + "grid {\n  " + cell + " . . .\n}\n");
    REQUIRE(r.program == nullptr && !r.diagnostics.empty());
    return r.diagnostics.front().code;
  };
  CHECK(bad("let fn(val) val+1\n", "WAIT(fn)") == Code::ARITY);
  CHECK(bad("let fn(val) val+1\n", "WAIT(fn(1,2))") == Code::ARITY);
  CHECK(bad("let fn(val,wal) val+wal\n", "WAIT(fn(1))") == Code::ARITY);
  CHECK(bad("let one 1\n", "WAIT(one(2))") == Code::UNKNOWN_NAME);
  CHECK(bad("let fn(val) val+wal\n") == Code::UNKNOWN_NAME);
  CHECK(bad("let fn(val) fn(val)\n") == Code::UNKNOWN_NAME);
  CHECK(bad("let fn(val,val) val\n") == Code::DUPLICATE);
  CHECK(bad("let fn(t) t\n") == Code::DUPLICATE);
  CHECK(bad("let one 1\nlet fn(one) one\n") == Code::DUPLICATE);
  CHECK(bad("let g(g) 1\n") == Code::DUPLICATE);
  CHECK(bad("let fn() 1\n") == Code::SYNTAX);
  CHECK(bad("let fn(val 1\n") == Code::SYNTAX);
  CHECK(bad("let fn(val,) 1\n") == Code::SYNTAX);
  CHECK(bad("let fn(a1,a2,a3,a4,a5,a6,a7,a8,a9) 1\n") == Code::OUT_OF_RANGE);
}
TEST(expr, lists) {
  CHECK_EQ(eval("seq(0,7,8,9)"), 7);
  CHECK_EQ(eval("seq(5,7,8,9)"), 9);
  CHECK_EQ(eval("seq(-1,7,8,9)"), 9);
  CHECK_EQ(eval("seq(0x80000000,4)"), 4);
  CHECK_EQ(eval("1+seq(1,2,seq(1,30,40),5)*2"), 81);
  CHECK_EQ(eval("0?pick(1,2):seq(1,3,4)"), 4);
  CHECK_EQ(eval("pick(1,2,3)"), 3);  // the test environment draws the highest value
  CHECK_EQ(eval("pick(6)"), 6);
  CHECK_EQ(compileExpr("seq( n , 1 , (2+1) )").result->text, std::string("seq(n,1,2+1)"));
  CHECK(exprError("seq(1)") == Code::ARITY);
  CHECK(exprError("pick()") == Code::SYNTAX);
  CHECK(exprError("seq(1,2") == Code::SYNTAX);
  std::string longest = "pick(1";
  for (int i = 0; i < 254; ++i) longest += ",1";  // 255 values and the pick
  CHECK(compileExpr(longest + ")").result.has_value());
  CHECK_EQ(exprError(longest + ",1)"), Code::EXPR_LIMIT);
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Sequence, 1}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Pick, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Pick, INT32_MAX}}, false}));
}
TEST(source, let_names_an_expression) {
  const std::string head = "helix 0.1\nsize 2 1\nwalker A 0 0 E FREE\n";
  const std::string text = head + "let half beat/2 // note\nlet long half*3\ngrid {\n  PLAY(half*2) {long}\n}\n";
  const auto c = compile(text);
  REQUIRE(c.program != nullptr);
  CHECK_EQ(c.program->lets.size(), size_t{2});
  CHECK_EQ(formatProgram(*c.program), text);
  // A let is one value: its own precedence never leaks into the use.
  const auto sum = compile(head + "let sum 1 + 2\ngrid {\n  {sum*2} .\n}\n");
  REQUIRE(sum.program != nullptr);
  CHECK_EQ(sum.program->lets[0].text, std::string("1+2"));
  CHECK(compileCell(*c.program, "PLAY(long)").ok);
  CHECK(!compileCell(*c.program, "PLAY(longer)").ok);
  const auto code = [&](const std::string& lets) {
    const auto bad = compile(head + lets + "\ngrid {\n  . .\n}\n");
    REQUIRE(!bad.diagnostics.empty());
    return bad.diagnostics[0].code;
  };
  CHECK(code("let a1 1\nlet a1 2") == Code::DUPLICATE);
  for (const char* taken : {"beat", "r3", "rand", "cell", "seq", "t"}) CHECK(code("let " + std::string(taken) + " 1") == Code::DUPLICATE);
  CHECK(code("let one two\nlet two 1") == Code::UNKNOWN_NAME);  // only earlier names, so no cycles
  CHECK(code("let me me") == Code::UNKNOWN_NAME);
  CHECK(code("let one") == Code::ARITY);
  CHECK(code("let 1a 2") == Code::SYNTAX);
  CHECK(code("let one 1+") == Code::SYNTAX);
  // Repeated doubling hits the operation limit instead of growing without bound.
  std::string doubling = "let g0 1";
  for (int i = 1; i < 12; ++i) doubling += "\nlet g" + std::to_string(i) + " g" + std::to_string(i - 1) + "+g" + std::to_string(i - 1);
  CHECK(code(doubling) == Code::EXPR_LIMIT);
}
TEST(expr, verifier_rejects_bad_bytecode) {
  CHECK(!verifyExpr({}));
  CHECK(!verifyExpr({{{ExprOpCode::Add, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Push, 1}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Jump, 0}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Push, 1}, {ExprOpCode::Jump, 9}}, false}));
  CHECK(!verifyExpr({{{ExprOpCode::Register, 16}}, false}));
  CHECK(verifyExpr({{{ExprOpCode::Push, 1}}, false}));
}
TEST(expr, random_round_trip) {
  // Random trees printed with full parentheses must equal their canonical spelling.
  std::mt19937 rng(7);
  const std::function<std::string(int)> make = [&](int depth) -> std::string {
    if (depth == 0 || rng() % 4 == 0) return rng() % 3 ? std::to_string(rng() % 50) : "r" + std::to_string(rng() % 16);
    static const char* ops[] = {"+", "-", "*", "/", "%", "<<", ">>", "<", "<=", ">", ">=", "==", "!=", "&", "^", "|", "&&", "||"};
    if (rng() % 6 == 0) return std::string(1, "-!~+"[rng() % 4]) + "(" + make(depth - 1) + ")";
    if (rng() % 6 == 0) return "((" + make(depth - 1) + ")?(" + make(depth - 1) + "):(" + make(depth - 1) + "))";
    return "((" + make(depth - 1) + ")" + ops[rng() % 18] + "(" + make(depth - 1) + "))";
  };
  for (int i = 0; i < 3000; ++i) eval(make(4));
}

TEST(source, fixture_parses_and_round_trips) {
  const auto p = build(kFixture);
  CHECK_EQ(p->width, 6);
  CHECK_EQ(p->height, 4);
  CHECK_EQ(formatProgram(*p), kFixture);
  CHECK_EQ(p->cellSpans[1].line, 5u);
  CHECK_EQ(p->cellSpans[1].column, 5u);
}
TEST(source, defaults) {
  const auto p = build(kFixture);
  CHECK_EQ(p->root, 440.0);
  CHECK_EQ(p->milliBpm, 120000u);
  CHECK_EQ(p->ppqn, 960u);
  CHECK_EQ(p->seed, 1u);
  CHECK(p->boundary == Boundary::Wrap);
  CHECK(p->collision == Collision::Pass);
}
TEST(source, canonical_form_is_stable) {
  const std::string messy =
      "// opening note\r\nhelix   0.1\r\n\r\nsize 8 2 // eight wide\nbpm 97.50\nroot 261.6255653006\nseed 4294967295\nboundary wall\ncollision CROSS\n"
      "origin 3 1\nppqn 480\nbarrier meet 2\ninstrument g \"a \\\"b\\\\.scsyndef\" \"n\" gated {\n // inside\n freq f\n gate g // the gate\n param a amp -0.5 1e3 7\n out out 2\n}\n"
      "walker A 0 0 E FREE g\nwalker B 1 1 NW ABSOLUTE\ngrid {\n"
      "  [3.1,-7]. [white]. [black]. \xE2\x86\x92 \xE2\x86\x98 STOP {1 + 2*(3)} [grey,5]BR( E , W )\n"
      "  BR(S,N) BR(N,E) PLAY PLAY( 960 / 2 ) SET(a, v & 0xFF) SYNC(meet) INST(g) [ 11.2 , +4 ]FORK(SW)\n}\n// closing note\n";
  const auto p = build(messy);
  const std::string once = formatProgram(*p);
  const std::string want =
      "// opening note\nhelix 0.1\nsize 8 2 // eight wide\nbpm 97.5\nroot 261.6255653006\nseed 4294967295\nboundary wall\ncollision CROSS\n"
      "origin 3 1\nppqn 480\nbarrier meet 2\ninstrument g \"a \\\"b\\\\.scsyndef\" \"n\" gated {\n  // inside\n  freq f\n  gate g // the gate\n  param a amp -0.5 1000.0 7\n  out out 2\n}\n"
      "walker A 0 0 E FREE g\nwalker B 1 1 NW ABSOLUTE\ngrid {\n"
      "  [3.1,-7]. [white]. [black]. > \xE2\x86\x98 @ {1+2*3} [grey,5]_\n"
      "  | BR(N,E) PLAY PLAY(960/2) SET(a,v&0xff) SYNC(meet) INST(g) [11.2,4]FORK(SW)\n}\n// closing note\n";
  CHECK_EQ(once, want);
  const auto q = build(once);
  CHECK_EQ(formatProgram(*q), once);
  CHECK(q->grid.cells() == p->grid.cells());
}
TEST(source, rejects_malformed_shapes) {
  const auto with = [](const std::string& decl, const std::string& rows) { return "helix 0.1\n" + decl + "grid {\n" + rows + "}\n"; };
  const std::string ok = "size 2 2\nwalker A 0 0 E FREE\n";
  CHECK_EQ(compileError(with(ok, ". .\n")), Code::GRID_SHAPE);
  CHECK_EQ(compileError(with(ok, ". .\n. .\n. .\n")), Code::GRID_SHAPE);
  CHECK_EQ(compileError(with(ok, ". . .\n. .\n")), Code::GRID_SHAPE);
  CHECK_EQ(compileError(with(ok, ".\n. .\n")), Code::GRID_SHAPE);
  CHECK_EQ(compileError(with("walker A 0 0 E FREE\n", ".\n")), Code::MISSING);
  CHECK_EQ(compileError(with("size 1 1\n", ".\n")), Code::MISSING);
  CHECK_EQ(compileError(with("size 1 1\nsize 1 1\nwalker A 0 0 E FREE\n", ".\n")), Code::DUPLICATE);
  CHECK_EQ(compileError(with("size 1 1\nwalker A 0 0 E FREE\nwalker A 0 0 E FREE\n", ".\n")), Code::DUPLICATE);
  CHECK_EQ(compileError(with("size 1025 1\nwalker A 0 0 E FREE\n", ".\n")), Code::OUT_OF_RANGE);
  CHECK_EQ(compileError(with("size 0 1\nwalker A 0 0 E FREE\n", ".\n")), Code::OUT_OF_RANGE);
  CHECK_EQ(compileError(with("size 1 1\nwalker A 1 0 E FREE\n", ".\n")), Code::BAD_START);
  CHECK_EQ(compileError(with("size 1 1\nwalker A 0 0 E FREE\n", "[black].\n")), Code::BAD_START);
  CHECK_EQ(compileError(with("size 1 1\nwalker A 0 0 E FREE nope\n", ".\n")), Code::UNKNOWN_NAME);
  CHECK_EQ(compileError(with("size 1 1\nwalker A 0 0 east FREE\n", ".\n")), Code::UNKNOWN_NAME);
  CHECK_EQ(compileError(with("size 1 1\nWalker A 0 0 E FREE\n", ".\n")), Code::UNKNOWN_NAME);
  CHECK_EQ(compileError(with(ok, ". .\n. .\n") + "extra\n"), Code::SYNTAX);
  CHECK_EQ(compileError("helix 0.1\nsize 1 1\nwalker A 0 0 E FREE\ngrid {\n.\n"), Code::SYNTAX);
  CHECK_EQ(compileError("helix 0.2\nsize 999999999 1\n"), Code::BAD_VERSION);
  CHECK_EQ(compileError(""), Code::BAD_VERSION);
  CHECK_EQ(compileError(std::string("helix 0.1\n// \xC3\x28\n")), Code::INVALID_UTF8);
  CHECK_EQ(compileError(std::string("helix 0.1\n// \xED\xA0\x80\n")), Code::INVALID_UTF8);
  CHECK_EQ(compileError(std::string("helix 0.1\n// \xE2\x86")), Code::INVALID_UTF8);
  CHECK_EQ(compileError(std::string(kMaxSourceBytes + 1, ' ')), Code::FILE_TOO_LARGE);
}
TEST(source, rejects_bad_cells) {
  const auto cell = [](const std::string& c) { return compileError("helix 0.1\nsize 1 1\nwalker A 0 0 E FREE\ngrid {\n" + c + "\n}\n"); };
  for (const char* bad : {"[white]>", "[black,1].", "[12.0].", "[0.3].", "[red].", "[1.1,2147483648].", "[1.1,x]."}) CHECK_EQ(cell(bad), Code::BAD_CELL);
  for (const char* bad : {"PLAY()", "WAIT", "WAIT(1,2)", ">(1)", "COPY(1,2)"}) CHECK((cell(bad) == Code::ARITY) || (cell(bad) == Code::SYNTAX));
  for (const char* bad : {"FROB", "FORK(east)", "INST(x)", "SET(x,1)", "SYNC(x)", "EXPR", "12a"}) CHECK((cell(bad) == Code::UNKNOWN_NAME) || (cell(bad) == Code::SYNTAX));
  for (const char* bad : {"{1", "WAIT(1", "[0.0", "[0.0]", "..", "{1}2", "12"}) CHECK_EQ(cell(bad), Code::SYNTAX);
}
TEST(source, instrument_rules) {
  const auto inst = [](const std::string& life, const std::string& body) {
    return "helix 0.1\nsize 1 1\nwalker A 0 0 E FREE\ninstrument i \"p\" \"n\" " + life + " {\n" + body + "}\ngrid {\n.\n}\n";
  };
  build(inst("oneshot", "freq f\n"));
  build(inst("persistent", "freq f\ngate g\nlength l\n"));
  build(inst("gated", "freq f\ngate g\nlength l\n"));
  CHECK(formatProgram(*build(inst("persistent", " length l\ngate g\n freq f\n"))).find("persistent {\n  length l\n  gate g\n  freq f\n}") != std::string::npos);
  CHECK_EQ(compileError(inst("persistent", "freq f\n")), Code::MISSING);
  CHECK_EQ(compileError(inst("oneshot", "freq f\nlength l\n")), Code::MISSING);
  CHECK_EQ(compileError(inst("gated", "freq f\ngate g\nlength g\n")), Code::DUPLICATE);
  CHECK_EQ(compileError(inst("gated", "freq f\ngate g\nlength a\nlength b\n")), Code::DUPLICATE);
  CHECK_EQ(compileError(inst("sustained", "freq f\n")), Code::UNKNOWN_NAME);
  build(inst("oneshot", ""));  // unpitched
  CHECK_EQ(compileError(inst("gated", "freq f\n")), Code::MISSING);
  CHECK_EQ(compileError(inst("oneshot", "freq f\ngate g\n")), Code::MISSING);
  CHECK_EQ(compileError(inst("oneshot", "freq f\nfreq g\n")), Code::DUPLICATE);
  CHECK_EQ(compileError(inst("oneshot", "freq f\nparam a f 0 1 0\n")), Code::DUPLICATE);
  CHECK_EQ(compileError(inst("oneshot", "freq f\nparam a b 1 0 0\n")), Code::OUT_OF_RANGE);
  CHECK_EQ(compileError(inst("oneshot", "freq f\nparam a b 0 1e39 0\n")), Code::OUT_OF_RANGE);
  CHECK_EQ(compileError(inst("oneshot", "freq f\nparam a b 0 1 65536\n")), Code::OUT_OF_RANGE);
  CHECK_EQ(compileError(inst("forever", "freq f\n")), Code::UNKNOWN_NAME);
}
TEST(source, reports_several_errors_with_spans) {
  const auto r = compile("helix 0.1\nsize 1 1\nroot 0\nbpm 1000\nwalker A 0 0 E FREE\ngrid {\nWOW\n}\n");
  REQUIRE(r.diagnostics.size() == 3);
  CHECK_EQ(r.diagnostics[0].span->line, 3u);
  CHECK_EQ(r.diagnostics[1].span->line, 4u);
  CHECK_EQ(r.diagnostics[2].span->line, 7u);
}
TEST(source, opcode_table_is_frozen) {
  // Changing any existing ID breaks saved programs that use op() or i.
  std::string all;
  uint16_t id = 0;
  std::string previous;
  for (const auto& info : opcodeTable()) {
    CHECK_EQ(info.id, id);
    if (id >= 20 && id < 100) {  // the first hundred were sorted, later ones are appended
      CHECK(previous < std::string(info.spelling));
      previous = std::string(info.spelling);
    }
    all += std::string(info.spelling) + " ";
    ++id;
  }
  CHECK_EQ(all, std::string(". > \xE2\x86\x98 v \xE2\x86\x99 < \xE2\x86\x96 ^ \xE2\x86\x97 @ 0 1 2 3 4 5 6 7 8 9 ! # $ % & * + - / : = ? ANCHOR BR BROADCAST COMMA COPY D "
                            "DILATE DISTANCE DRIFT ERODE EXPR FIFTH FLOOD FORK G HOLD INST INTERLEAVE INV INVERT J JOIN KILL L MERGE MIRRORX MIRRORY MOVE O OCT PLAY R RECV "
                            "RELEASE REST RETURN ROLLX ROLLY ROOT ROTATE S SEND SET SHUFFLE SPAWN STORE SYNC TEMPER TILE TRACE TRANSPOSE U WAIT X XOR \\ _ c e g h i l m p w | ~ IF "));
}
TEST(source, text_helpers) {
  CHECK_EQ(formatDecimal(440), std::string("440.0"));
  CHECK_EQ(formatDecimal(0.1), std::string("0.1"));
  CHECK_EQ(formatDecimal(-0.0), std::string("0.0"));
  CHECK_EQ(*parseDecimal("1e-3"), 0.001);
  for (const char* bad : {"", ".5", "5.", "1e", "nan", "inf", "0x1", "1,5", " 1", "1e999"}) CHECK(!parseDecimal(bad));
  CHECK_EQ(*parseUnsigned("18446744073709551615", UINT64_MAX), UINT64_MAX);
  CHECK(!parseUnsigned("18446744073709551616", UINT64_MAX));
  CHECK(!parseUnsigned("256", 255));
}
TEST(source, bounded_fuzz) {
  // Mutated and truncated sources must compile or fail cleanly. Successes must round-trip.
  const std::string seed = source("barrier b 2\nwalker A 0 0 E FREE glass\n" + std::string(kInstruments),
                                  "[3.1,-7]PLAY(t%7+1) {r1?2:3} [white]. BR(N,E)\nSET(position,1) SYNC(b) [black]. FORK(E)\n");
  build(seed);
  std::mt19937 rng(11);
  int compiled = 0;
  for (int i = 0; i < 20000; ++i) {
    std::string s = seed;
    const int edits = 1 + static_cast<int>(rng() % 4);
    for (int e = 0; e < edits; ++e) {
      const size_t at = rng() % s.size();
      switch (rng() % 4) {
        case 0: s[at] = static_cast<char>(rng() % 256); break;
        case 1: s.erase(at, 1 + rng() % 6); break;
        case 2: s.insert(at, 1, "(){}[],.0-/\"\n "[rng() % 14]); break;
        default: s.insert(at, s.substr(rng() % s.size(), rng() % 20)); break;
      }
      if (s.empty()) s = " ";
    }
    const auto r = compile(s);
    CHECK((r.program == nullptr) == !r.diagnostics.empty());
    if (r.program) {
      ++compiled;
      const std::string f = formatProgram(*r.program);
      const auto again = compile(f);
      REQUIRE(again.program != nullptr);
      CHECK_EQ(formatProgram(*again.program), f);
      CHECK(again.program->grid.cells() == r.program->grid.cells());
    }
  }
  CHECK(compiled > 100);
}

TEST(source, documented_opcode_table) {
  std::ifstream f(HELIX_SOURCE_DIR "/docs/language.md");
  const std::string doc((std::istreambuf_iterator<char>(f)), {});
  REQUIRE(!doc.empty());
  for (uint16_t id = 0; id < opcodeTable().size(); ++id) {
    const auto* info = opcodeInfo(id);
    REQUIRE(info != nullptr);
    const size_t at = doc.find("| " + std::to_string(id) + " | `");
    REQUIRE(at != std::string::npos);
    const std::string row = doc.substr(at, doc.find('\n', at) - at);
    if (row.find(info->description) == std::string::npos) check::fail(__FILE__, __LINE__, "docs/language.md is out of date for opcode " + std::to_string(id));
  }
}
