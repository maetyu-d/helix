#pragma once
#include <fstream>
#include <iterator>
#include <sstream>

#include "check.hpp"
#include "helix/arith.hpp"
#include "helix/machine.hpp"

namespace support {
using namespace helix;

inline ProgramPtr build(const std::string& source) {
  auto r = compile(source);
  for (const auto& d : r.diagnostics) std::printf("    compile: %s\n", describe(d).c_str());
  REQUIRE(r.program != nullptr);
  return r.program;
}
inline Code compileError(const std::string& source) {
  const auto r = compile(source);
  REQUIRE(r.program == nullptr);
  REQUIRE(!r.diagnostics.empty());
  return r.diagnostics.front().code;
}
// "size W H" is derived from the rows.
inline std::string source(const std::string& declarations, const std::string& rows) {
  std::istringstream in(rows);
  std::string line, body;
  int height = 0, width = 0;
  while (std::getline(in, line)) {
    if (line.find_first_not_of(' ') == std::string::npos) continue;
    ++height;
    if (height == 1) {
      int depth = 0;
      bool inside = false;
      for (char c : line) {
        if (c == '(' || c == '[' || c == '{') ++depth;
        if (c == ')' || c == ']' || c == '}') --depth;
        const bool blank = c == ' ' && depth == 0;
        if (!blank && !inside) ++width;
        inside = !blank;
      }
    }
    body += line + "\n";
  }
  return "helix 0.1\nsize " + std::to_string(width) + " " + std::to_string(height) + "\n" + declarations + "\ngrid {\n" + body + "}\n";
}
inline Machine machine(const std::string& declarations, const std::string& rows) { return Machine(build(source(declarations, rows))); }

inline std::string traceAll(Machine& m, uint64_t until, uint64_t chunk = UINT64_MAX) {
  std::string out;
  for (;;) {
    RunLimits l;
    l.maxSteps = chunk;
    const auto reason = m.runUntil(until, l);
    for (const auto& r : m.drainTrace()) out += traceJson(r, m.program()) + "\n";
    if (reason != StopReason::Steps) return out;
  }
}
inline bool saw(const std::vector<Diagnostic>& ds, Code c) {
  for (const auto& d : ds) if (d.code == c) return true;
  return false;
}
inline std::vector<int32_t> values(const Machine& m) {
  std::vector<int32_t> out;
  for (const auto& c : m.state().grid.cells()) out.push_back(c.value);
  return out;
}
inline std::string readAll(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
inline const char* kInstruments =
    "instrument glass \"defs/glass.scsyndef\" \"glass\" gated {\n  freq freq\n  gate gate\n  out out 0\n"
    "  param amplitude amp 0.0 0.2 16384\n  param position pan -1.0 1.0 32768\n}\n"
    "instrument ping \"defs/ping.scsyndef\" \"ping\" oneshot {\n  freq freq\n  param amplitude amp 0.0 1.0 32768\n}\n";
}  // namespace support
