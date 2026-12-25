#pragma once
// A deliberately small test harness, so that configuring never needs the network.
#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace check {

struct Case { std::string suite, name; void (*run)(); };
inline std::vector<Case>& cases() { static std::vector<Case> all; return all; }
inline int& failures() { static int n = 0; return n; }
inline int& assertions() { static int n = 0; return n; }
struct Register { Register(const char* s, const char* n, void (*f)()) { cases().push_back({s, n, f}); } };

template <class T> std::string show(const T& v) {
  if constexpr (requires(std::ostream& o) { o << v; }) { std::ostringstream o; o.precision(17); o << v; return o.str(); }
  else if constexpr (requires { v.begin(); }) { std::string s = "["; for (const auto& e : v) s += show(e) + " "; return s + "]"; }
  else return "<value>";
}
inline void fail(const char* file, int line, const std::string& what) {
  ++failures();
  std::printf("    %s:%d: %s\n", file, line, what.c_str());
}
struct Abort {};

}  // namespace check

#define TEST(suite, name)                                                        \
  static void test_##suite##_##name();                                           \
  static const check::Register register_##suite##_##name(#suite, #name, test_##suite##_##name); \
  static void test_##suite##_##name()
#define CHECK(cond) \
  do { ++check::assertions(); if (!(cond)) check::fail(__FILE__, __LINE__, "expected " #cond); } while (0)
#define REQUIRE(cond) \
  do { ++check::assertions(); if (!(cond)) { check::fail(__FILE__, __LINE__, "required " #cond); throw check::Abort{}; } } while (0)
#define CHECK_EQ(a, b)                                                                      \
  do { ++check::assertions(); const auto a_ = (a); const auto b_ = (b);                    \
    if (!(a_ == b_)) check::fail(__FILE__, __LINE__, #a " == " #b "\n      got  " + check::show(a_) + "\n      want " + check::show(b_)); } while (0)
#define CHECK_NEAR(a, b, tol)                                                               \
  do { ++check::assertions(); const double a_ = (a), b_ = (b);                               \
    if (!(std::fabs(a_ - b_) <= (tol))) check::fail(__FILE__, __LINE__, #a " near " #b " got " + check::show(a_) + " want " + check::show(b_)); } while (0)
