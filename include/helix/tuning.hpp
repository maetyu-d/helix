#pragma once
#include <cstdint>
#include <optional>
#include <string>

namespace helix {

inline constexpr int64_t kPitchLimit = 10'000'000;
inline constexpr uint64_t kLog2Fifth = 10790653543520307103ULL;  // floor(log2(3/2) * 2^64)

constexpr uint64_t fifthPhase(int64_t fifths) { return static_cast<uint64_t>(fifths) * kLog2Fifth; }
// Frequency in Hz, or nothing outside 1-20000 Hz. Exponent bounds are checked before exp2.
std::optional<double> frequency(double root, int64_t fifths, int64_t octaves);
double centsInOctave(int64_t fifths);               // 0 <= cents < 1200
double driftCents(int64_t fifths);                  // F log2(3/2) less the tempered 7F/12 octaves
std::string ratioText(int64_t fifths, int64_t octaves);  // symbolic powers of 2 and 3

}  // namespace helix
