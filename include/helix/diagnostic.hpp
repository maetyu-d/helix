#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace helix {

enum class Severity : uint8_t { Warning, Error };

#define HELIX_CODES(X)                                                                        \
  /* compile */                                                                               \
  X(FILE_TOO_LARGE) X(INVALID_UTF8) X(BAD_VERSION) X(SYNTAX) X(DUPLICATE) X(UNKNOWN_NAME)     \
  X(OUT_OF_RANGE) X(MISSING) X(GRID_SHAPE) X(BAD_CELL) X(ARITY) X(BAD_START) X(EXPR_LIMIT)    \
  /* runtime warnings */                                                                      \
  X(DIV_ZERO) X(UNDERFLOW_STACK) X(BOUNDS) X(FREQUENCY_RANGE) X(NO_TARGET) X(MUTATE_SKIPPED)  \
  /* runtime faults */                                                                        \
  X(STACK_OVERFLOW) X(BAD_REGISTER) X(BAD_JUMP) X(BAD_WRITE) X(BAD_OPCODE) X(PITCH_RANGE)     \
  X(BAD_DURATION) X(NO_INSTRUMENT) X(BAD_PARAMETER) X(BAD_RECT) X(BAD_ARGUMENT)               \
  X(UNKNOWN_WALKER) X(SELF_JOIN) X(BAD_BIRTH) X(INBOX_OVERFLOW) X(EXPR_INVALID)               \
  /* session */                                                                               \
  X(DEADLOCK) X(LIMIT_INSTRUCTIONS) X(LIMIT_ROUNDS) X(LIMIT_CELLS) X(LIMIT_EVENTS)            \
  X(LIMIT_WALKERS) X(BAD_SNAPSHOT)                                                            \
  /* transport */                                                                             \
  X(TRANSPORT) X(TIMEOUT) X(ASSET) X(LATE) X(VOICE_STOLEN) X(OVERDUE) X(IO)

enum class Code : uint16_t {
#define X(name) name,
  HELIX_CODES(X)
#undef X
};
std::string_view codeName(Code code);

struct SourceSpan {
  uint32_t offset = 0;  // bytes
  uint32_t length = 0;  // bytes
  uint32_t line = 1;    // 1-based
  uint32_t column = 1;  // 1-based, in code points
};

struct Coordinate {
  int32_t x = 0, y = 0;
  bool operator==(const Coordinate&) const = default;
};

struct Diagnostic {
  Code code{};
  Severity severity = Severity::Error;
  std::string message;
  std::optional<SourceSpan> span{};
  std::optional<uint64_t> tick{};
  std::optional<uint32_t> walker{};
  std::optional<Coordinate> at{};
};
std::string describe(const Diagnostic& d);

}  // namespace helix
