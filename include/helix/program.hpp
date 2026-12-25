#pragma once
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "helix/diagnostic.hpp"
#include "helix/expr.hpp"
#include "helix/grid.hpp"

namespace helix {

enum class Mode : uint8_t { Absolute, Relative, Free };
enum class Boundary : uint8_t { Wrap, Wall };
enum class Collision : uint8_t { Pass, Bounce, Swap, Cross, Fuse, Split, Mutate };
std::string_view modeName(Mode m);
std::string_view collisionName(Collision c);

struct WalkerDecl {
  std::string name;
  int32_t x = 0, y = 0;
  int dir = 0;
  Mode mode = Mode::Absolute;
  int32_t instrument = -1;
};
struct ParamBinding {
  std::string logical, control;
  int32_t name = -1;  // index into Program::paramNames
  double minimum = 0, maximum = 0;
  uint16_t initial = 0;
};
struct InstrumentDecl {
  std::string alias, path, definition;
  bool gated = false;
  bool persistent = false;  // gated, and one node per walker is kept and retuned
  std::string freq, gate, out, length;  // server control names, empty when unbound
  uint32_t outValue = 0;
  std::vector<ParamBinding> params;
  int findParam(int32_t name) const;
};
struct BarrierDecl { std::string name; uint32_t count = 1; };

struct Operand {
  enum class Kind : uint8_t { Expr, Direction, Instrument, Param, Barrier };
  Kind kind = Kind::Expr;
  int32_t index = 0;
  ExprCode expr;
};
struct OperandTuple {
  uint16_t opcode = 0;
  std::vector<Operand> args;
  std::string text;      // canonical instruction spelling
  std::string expanded;  // with every let written out, empty when it uses none
  const std::string& meaning() const { return expanded.empty() ? text : expanded; }
  bool usesRegionVisits() const;
};

// Records the order of lines and comments so the canonical writer can keep both.
enum class LineKind : uint8_t {
  Comment, Header, Size, Origin, Root, Bpm, Ppqn, Seed, BoundaryLine, CollisionLine, Walker, Barrier,
  Instrument, BindFreq, BindGate, BindOut, BindParam, InstrumentEnd, GridOpen, Row, GridClose, Let, BindLength
};
struct LayoutLine {
  LineKind kind{};
  uint32_t index = 0;  // walker, barrier, instrument, let or row
  uint32_t sub = 0;    // parameter within the instrument
  std::string comment;
};

inline constexpr size_t kMaxSourceBytes = 16u * 1024u * 1024u;
inline constexpr int32_t kMaxDimension = 1024;
inline constexpr size_t kMaxWalkers = 128;

struct Program {
  std::string source;
  int32_t width = 0, height = 0;
  int32_t originX = 0, originY = 0;
  double root = 440.0;
  uint32_t milliBpm = 120000, ppqn = 960, seed = 1;
  Boundary boundary = Boundary::Wrap;
  Collision collision = Collision::Pass;
  std::vector<WalkerDecl> walkers;
  std::vector<InstrumentDecl> instruments;
  std::vector<BarrierDecl> barriers;
  std::vector<LetDecl> lets;
  std::vector<std::string> paramNames;
  std::vector<OperandTuple> pool;  // [0] is empty, [1..64] are branch pairs
  Grid grid;
  std::vector<SourceSpan> cellSpans;  // row-major
  std::vector<LayoutLine> layout;
};
using ProgramPtr = std::shared_ptr<const Program>;

struct CompileResult {
  ProgramPtr program;  // null when any error was reported
  std::vector<Diagnostic> diagnostics;
};
CompileResult compile(std::string_view source);

// Compiles one cell token such as [3.1,-7]PLAY(480) against a program's declarations.
struct CellCompile {
  bool ok = false;
  Cell cell;                          // operand is set for shared or operand-free cells
  std::optional<OperandTuple> tuple;  // set when the instruction needs a new pool entry
  Diagnostic error;
};
CellCompile compileCell(const Program& program, std::string_view text);

std::string spellInstruction(const Cell& cell, const OperandTuple* tuple);
std::string spellCell(const Cell& cell, const OperandTuple* tuple);
std::string formatProgram(const Program& program);
// Writes the program with a different grid. Tuple lookup covers runtime pool extensions.
using TupleLookup = const OperandTuple* (*)(const void* context, uint32_t index);
std::string formatProgram(const Program& program, const Grid& grid, TupleLookup lookup, const void* context);
std::string newDocumentSource(int32_t width, int32_t height);

}  // namespace helix
