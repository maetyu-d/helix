#include "helix/diagnostic.hpp"

namespace helix {

std::string_view codeName(Code code) {
  // <math.h> may define UNDERFLOW as a macro, so the enumerator carries a suffix.
  if (code == Code::UNDERFLOW_STACK) return "UNDERFLOW";
  switch (code) {
#define X(name) \
  case Code::name: return #name;
    HELIX_CODES(X)
#undef X
  }
  return "UNKNOWN";
}

std::string describe(const Diagnostic& d) {
  std::string out;
  if (d.span) out += std::to_string(d.span->line) + ":" + std::to_string(d.span->column) + ": ";
  out += d.severity == Severity::Error ? "error " : "warning ";
  out += codeName(d.code);
  if (d.tick) out += " tick " + std::to_string(*d.tick);
  if (d.walker) out += " walker " + std::to_string(*d.walker);
  if (d.at) out += " at (" + std::to_string(d.at->x) + "," + std::to_string(d.at->y) + ")";
  out += ": " + d.message;
  return out;
}

}  // namespace helix
