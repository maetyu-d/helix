#include <cstdlib>
#include <filesystem>

#include "../support.hpp"

using namespace support;

namespace {
void compare(const std::string& name, uint64_t until) {
  const std::string root = HELIX_SOURCE_DIR;
  const std::string input = std::filesystem::exists(root + "/examples/" + name + ".hlx") ? "/examples/" : "/tests/golden/";
  Machine m(build(readAll(root + input + name + ".hlx")));
  m.setTracing(true);
  const std::string got = traceAll(m, until);
  const std::string path = root + "/tests/golden/" + name + ".jsonl";
  if (std::getenv("HELIX_UPDATE_GOLDEN") != nullptr) {
    std::ofstream(path, std::ios::binary) << got;
    return;
  }
  CHECK(!got.empty());
  CHECK(got == readAll(path));
}
}  // namespace

TEST(golden, stack) { compare("stack", 1); }
TEST(golden, drift) { compare("drift", 3); }
TEST(golden, ensemble) { compare("ensemble", 40); }
