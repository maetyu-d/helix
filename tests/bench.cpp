// Measures a 256 x 256 grid with 64 walkers. Prints what it measured and nothing else.
#include <chrono>
#include <cstdio>
#include <random>
#include <string>

#include "helix/machine.hpp"
#ifndef _WIN32
#include <sys/resource.h>
#endif

using namespace helix;

int main() {
  std::mt19937 rng(1);
  static const char* cells[] = {".", ".", ".", "[1.0].", "[2.1].", "[3.2].", "?", "3", "$", "[4.0]{x+y*2}", "R", "STORE(1,r1+1)"};
  std::string s = "helix 0.1\nsize 256 256\n";
  for (int i = 0; i < 64; ++i)
    s += "walker W" + std::to_string(i) + " " + std::to_string(i * 4) + " " + std::to_string(i * 4) + " E RELATIVE\n";
  s += "grid {\n";
  for (int y = 0; y < 256; ++y) {
    for (int x = 0; x < 256; ++x) s += (x % 16 == 15 ? std::string("WAIT(1)") : std::string(cells[rng() % 12])) + " ";
    s += "\n";
  }
  s += "}\n";
  using Clock = std::chrono::steady_clock;
  const auto t0 = Clock::now();
  const auto r = compile(s);
  const auto t1 = Clock::now();
  if (!r.program) return 1;
  Machine m(r.program);
  RunLimits limits;
  limits.maxSteps = 5'000'000;
  const auto reason = m.runUntil(UINT64_MAX, limits);
  const auto t2 = Clock::now();
  const auto snapshot = m.snapshot().serialise();
  const auto t3 = Clock::now();
  const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
  std::printf("compile_ms %.1f\nrun_ms %.1f\nstop %s\ninstructions %llu\nticks %llu\nfaults %llu\nns_per_instruction %.1f\n", ms(t0, t1), ms(t1, t2),
              std::string(stopReasonName(reason)).c_str(), static_cast<unsigned long long>(m.state().totals.instructions),
              static_cast<unsigned long long>(m.state().tick), static_cast<unsigned long long>(m.state().totals.faults),
              ms(t1, t2) * 1e6 / static_cast<double>(m.state().totals.instructions));
  std::printf("snapshot_bytes %zu\nsnapshot_ms %.1f\n", snapshot.size(), ms(t2, t3));
#ifndef _WIN32
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
#ifdef __APPLE__
  std::printf("peak_rss_bytes %ld\n", usage.ru_maxrss);
#else
  std::printf("peak_rss_bytes %ld\n", usage.ru_maxrss * 1024);
#endif
#endif
}
