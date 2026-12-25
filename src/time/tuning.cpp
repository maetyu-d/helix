#include "helix/tuning.hpp"

#include <cmath>

#include "helix/arith.hpp"

namespace helix {
namespace {
double phase(int64_t fifths) { return std::ldexp(static_cast<double>(fifthPhase(fifths)), -64); }
}  // namespace

std::optional<double> frequency(double root, int64_t fifths, int64_t octaves) {
  if (octaves > 16 || octaves < -16) return std::nullopt;  // root is within 1-20000 Hz
  const double hz = root * std::exp2(static_cast<double>(octaves) + phase(fifths));
  if (hz < 1.0 || hz > 20000.0) return std::nullopt;
  return hz;
}

double centsInOctave(int64_t fifths) { return 1200.0 * phase(fifths); }

double driftCents(int64_t fifths) {
  // 1200 F (log2(3/2) - 7/12), so twelve fifths east give +23.46 and twelve west -23.46.
  return static_cast<double>(fifths) * 1.9550008653874178;
}

std::string ratioText(int64_t fifths, int64_t octaves) {
  // The normalised pitch class is 3^F / 2^(F + floor(F log2(3/2))). The floor comes from the
  // same fixed-point constant: high word of F * K in exact signed arithmetic.
  const bool negative = fifths < 0;
  const uint64_t magnitude = negative ? 0 - static_cast<uint64_t>(fifths) : static_cast<uint64_t>(fifths);
  const uint64_t lowProduct = magnitude * (kLog2Fifth & 0xffffffffu);
  const uint64_t highProduct = magnitude * (kLog2Fifth >> 32);
  const auto whole = static_cast<int64_t>((highProduct + (lowProduct >> 32)) >> 32);
  const int64_t floorOctaves = negative ? -whole - 1 : whole;
  const int64_t twos = octaves - fifths - floorOctaves;
  if (fifths == 0 && octaves == 0) return "1";
  if (fifths == 0) return "2^" + std::to_string(octaves);
  std::string out = "3^" + std::to_string(fifths);
  if (twos != 0) out += " * 2^" + std::to_string(twos);
  return out;
}

}  // namespace helix
