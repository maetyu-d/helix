#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "helix/diagnostic.hpp"

namespace helix {

enum class ExprOpCode : uint8_t {
  Push, Name, Register, Call,
  Negate, LogicalNot, BitNot,
  Add, Sub, Mul, Div, Rem, Shl, Shr, Lt, Le, Gt, Ge, Eq, Ne, And, Xor, Or,
  JumpIfZero,  // pops
  Jump,
  Min, Max, Abs, Random,
  Sequence,  // arg values below them an index
  Pick,      // arg values
  Euclid,    // hits, steps, index
  Chance,    // percent
  Every,     // period, index
  Clamp,     // value, low, high
  Ramp,      // index, steps, from, to
  Bounce,    // index, steps
  ScaleFifths,  // degree, mode
  ScaleOctaves,  // degree, mode
  Wrap,      // value, low, high
  Fold,      // value, low, high
  Bit,       // value, index
  Rotate,    // value, by, width
  Lfsr       // value, width
};

enum class ExprName : uint8_t {
  Tick, EventCount, Executed, X, Y, Width, Height, Walker, Direction, Fifth, Octave, Hue, Light,
  Value, Area, RegionWidth, RegionHeight, Edge, CentroidX, CentroidY, RegionVisits,
  Beat
};
enum class ExprCall : uint8_t { Cell, Hue, Light, Opcode, Visits };

struct ExprOp {
  ExprOpCode op{};
  int32_t arg = 0;  // literal, name, register, call or absolute jump target
};

struct ExprCode {
  std::vector<ExprOp> ops;
  bool usesRegionVisits = false;
};

inline constexpr size_t kMaxExprOps = 256;
inline constexpr int kMaxExprDepth = 64;

struct ExprEnv {
  virtual ~ExprEnv() = default;
  virtual int32_t name(ExprName n) = 0;
  virtual int32_t reg(int32_t index) = 0;
  virtual int32_t call(ExprCall c, int32_t x, int32_t y) = 0;
  virtual void divideByZero() = 0;
  virtual int32_t random(int32_t bound) = 0;  // 0 to bound-1, or 0 without a draw when bound < 1
};

// A named expression. Its code is copied to every use, so it is evaluated there each time.
// With parameters it is a pattern: every use writes its arguments into the body.
struct LetDecl {
  std::string name, text, expanded;
  ExprCode code;
  std::vector<std::string> params;
};
inline constexpr size_t kMaxLetParams = 8;
inline constexpr size_t kMaxLets = 256;
bool isExprWord(std::string_view word);  // already means something in an expression

struct ExprResult {
  ExprCode code;
  std::string text;      // canonical spelling
  std::string expanded;  // the same with every let written out
};
struct ExprError {
  Code code = Code::SYNTAX;
  std::string message;
  size_t offset = 0;  // bytes from the start of the parsed text
  size_t length = 1;
};

// Exactly one of the results is set.
struct ExprCompile {
  std::optional<ExprResult> result;
  ExprError error;
};
// `params` are names that stand for arguments while the body of a let is checked.
ExprCompile compileExpr(std::string_view text, const std::vector<LetDecl>* lets = nullptr,
                        const std::vector<std::string>* params = nullptr);
bool verifyExpr(const ExprCode& code);
int32_t evalExpr(const ExprCode& code, ExprEnv& env);  // code must have passed verifyExpr

}  // namespace helix
