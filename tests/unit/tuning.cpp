#include "../support.hpp"
#include "helix/tempo.hpp"

using namespace support;

TEST(tuning, constant_is_floor_log2_of_three_halves) {
  // Digit-by-digit log2(3/2): square x in [1,2), emit a bit and halve whenever it reaches 2.
  // x carries 124 fractional bits in 32-bit limbs, far more than 64 squarings consume.
  constexpr int kLimbs = 10;                       // 1 integer limb and 9 fractional limbs
  std::array<uint32_t, kLimbs> x{};                // most significant limb first
  x[0] = 1;
  x[1] = 0x80000000u;
  uint64_t bits = 0;
  for (int i = 0; i < 64; ++i) {
    std::array<uint64_t, 2 * kLimbs> wide{};
    for (int a = kLimbs - 1; a >= 0; --a) {
      uint64_t carry = 0;
      for (int b = kLimbs - 1; b >= 0; --b) {
        const uint64_t v = uint64_t{x[a]} * x[b] + wide[a + b + 1] + carry;
        wide[a + b + 1] = v & 0xffffffffu;
        carry = v >> 32;
      }
      wide[a] += carry;
    }
    for (int k = 0; k < kLimbs; ++k) x[k] = static_cast<uint32_t>(wide[k + 1]);
    bits <<= 1;
    if (x[0] >= 2) {
      bits |= 1;
      for (int k = kLimbs - 1; k > 0; --k) x[k] = (x[k] >> 1) | (x[k - 1] << 31);
      x[0] >>= 1;
    }
  }
  CHECK_EQ(bits, kLog2Fifth);
}
TEST(tuning, H01_ratios) {
  const std::pair<int, double> cases[] = {{0, 1.0}, {1, 1.5}, {-1, 4.0 / 3}, {2, 9.0 / 8}, {4, 81.0 / 64}, {12, 531441.0 / 524288}, {-12, 2.0 * 524288 / 531441}};
  for (const auto& [f, ratio] : cases) CHECK_NEAR(*frequency(440, f, 0) / (440 * ratio), 1.0, 1e-9);
}
TEST(tuning, H02_comma) {
  CHECK_NEAR(*frequency(440, 12, 0) / 446.00303649902344, 1.0, 1e-9);
  Machine m = machine("walker A 0 0 E FREE", "FIFTH(12) COMMA TEMPER @");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->u, 0);
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{1});
  CHECK_EQ(*frequency(440, m.pitch(*m.walker(1)).first, 0), 440.0);
}
TEST(tuning, negative_comma_truncates_towards_zero) {
  Machine m = machine("walker A 0 0 E FREE", "FIFTH(-25) OCT(3) COMMA TEMPER @");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{-2});
  CHECK_EQ(m.walker(1)->u, -1);
  CHECK_EQ(m.walker(1)->z, 3);
}
TEST(tuning, range_and_large_offsets) {
  CHECK(!frequency(440, 0, 6).has_value());
  CHECK(frequency(440, 0, 5).has_value());
  CHECK(!frequency(440, 0, 10000000).has_value());
  CHECK(!frequency(440, 0, -10000000).has_value());
  CHECK(!frequency(1, -1, -1).has_value());
  for (int64_t f : {-10000000, -9999999, 9999999, 10000000}) {
    const double hz = *frequency(440, f, 0);
    CHECK(hz >= 440 && hz < 880);
  }
}
TEST(tuning, octave_normalisation_is_monotone_with_phase) {
  for (int64_t f = -5000; f <= 5000; ++f) {
    const double exact = static_cast<double>(f) * std::log2(1.5);
    CHECK_NEAR(centsInOctave(f), 1200 * (exact - std::floor(exact)), 1e-6);
  }
}
TEST(tuning, drift_and_symbolic_ratio) {
  CHECK_NEAR(driftCents(12), 23.4600103846, 1e-6);
  CHECK_NEAR(driftCents(-12), -23.4600103846, 1e-6);
  CHECK_EQ(ratioText(0, 0), std::string("1"));
  CHECK_EQ(ratioText(1, 0), std::string("3^1 * 2^-1"));
  CHECK_EQ(ratioText(-1, 0), std::string("3^-1 * 2^2"));
  CHECK_EQ(ratioText(12, 0), std::string("3^12 * 2^-19"));
  CHECK_EQ(ratioText(-12, 0), std::string("3^-12 * 2^20"));
  CHECK_EQ(ratioText(0, -2), std::string("2^-2"));
}
TEST(tuning, T01_tempo) {
  CHECK_EQ(*tickToNanoseconds(960, 120000, 960), 500000000u);
  CHECK_EQ(*tickToNanoseconds(0, 120000, 960), 0u);
  CHECK_EQ(*tickToNanoseconds(1, 999000, 15360), 60000ull * 1000000000ull / (999000ull * 15360ull));
  // A century of ticks stays exact: whole minutes land on whole minutes.
  CHECK_EQ(*tickToNanoseconds(97ull * 480 * 60 * 24 * 36500, 97000, 480), 60ull * 60 * 24 * 36500 * 1000000000ull);
  CHECK(!tickToNanoseconds(UINT64_MAX, 1000, 1).has_value());
  for (uint64_t t : {0ull, 1ull, 959ull, 960ull, 123456789ull}) CHECK_EQ(nanosecondsToTick(*tickToNanoseconds(t, 97321, 959), 97321, 959), t);
}
TEST(tuning, osc_time_rounds_with_carry) {
  CHECK_EQ(unixToOscTime(0), 2208988800ull << 32);
  CHECK_EQ(unixToOscTime(500000000), (2208988800ull << 32) | 0x80000000ull);
  CHECK_EQ(unixToOscTime(999999999), (2208988800ull << 32) | 4294967292ull);
  CHECK_EQ(unixToOscTime(1000000000), 2208988801ull << 32);
}
