#pragma once
#include <bit>
#include <cstdint>
#include <limits>

// Total 32-bit arithmetic shared by glyphs and expressions. Nothing here overflows.
namespace helix {

constexpr int32_t low32(uint64_t v) { return std::bit_cast<int32_t>(static_cast<uint32_t>(v)); }
constexpr int32_t low32s(int64_t v) { return low32(static_cast<uint64_t>(v)); }
constexpr uint32_t word(int32_t v) { return std::bit_cast<uint32_t>(v); }

constexpr int32_t wrapAdd(int32_t a, int32_t b) { return low32(word(a) + word(b)); }
constexpr int32_t wrapSub(int32_t a, int32_t b) { return low32(word(a) - word(b)); }
constexpr int32_t wrapMul(int32_t a, int32_t b) { return low32(uint64_t{word(a)} * word(b)); }
constexpr int32_t wrapNeg(int32_t a) { return low32(0u - word(a)); }
constexpr int32_t shiftLeft(int32_t a, int32_t n) { return low32(word(a) << (word(n) & 31u)); }
constexpr int32_t shiftRight(int32_t a, int32_t n) {
  const uint32_t k = word(n) & 31u;
  const uint32_t fill = (a < 0 && k != 0) ? ~(0xffffffffu >> k) : 0u;
  return low32((word(a) >> k) | fill);
}
constexpr int32_t divide(int32_t a, int32_t b, bool& zero) {
  if (b == 0) { zero = true; return 0; }
  if (b == -1) return wrapNeg(a);
  return a / b;
}
constexpr int32_t remainder(int32_t a, int32_t b, bool& zero) {
  if (b == 0) { zero = true; return 0; }
  if (b == -1) return 0;
  return a % b;
}
constexpr int64_t floorMod(int64_t a, int64_t m) {
  const int64_t r = a % m;
  return r < 0 ? r + m : r;
}

constexpr uint32_t xorshift32(uint32_t& state) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}
constexpr uint32_t seedFor(uint32_t seed, uint32_t walkerId) {
  const uint32_t s = seed ^ (walkerId - 1u);
  return s == 0 ? 1u : s;
}

}  // namespace helix
