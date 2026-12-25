#include <cstring>

#include "check.hpp"

// helix_tests [SUITE[.NAME]]
int main(int argc, char** argv) {
  const std::string filter = argc > 1 ? argv[1] : "";
  int ran = 0, failed = 0;
  for (const auto& c : check::cases()) {
    const std::string full = c.suite + "." + c.name;
    if (!filter.empty() && filter != c.suite && filter != full) continue;
    const int before = check::failures();
    try {
      c.run();
    } catch (const check::Abort&) {
    } catch (const std::exception& e) {
      check::fail(full.c_str(), 0, std::string("exception ") + e.what());
    }
    ++ran;
    const bool ok = check::failures() == before;
    failed += !ok;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", full.c_str());
  }
  std::printf("%d case(s), %d assertion(s), %d failed\n", ran, check::assertions(), failed);
  return ran == 0 || failed != 0 ? 1 : 0;
}
