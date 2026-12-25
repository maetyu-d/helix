#include "helix/tempo.hpp"

namespace helix {

std::optional<uint64_t> tickToNanoseconds(uint64_t tick, uint32_t milliBpm, uint32_t ppqn) {
  // seconds = tick * 60000 / d. Quotient and remainder keep every product within 64 bits.
  const uint64_t d = uint64_t{milliBpm} * ppqn;
  const uint64_t groups = tick / d;
  if (groups > 300000) return std::nullopt;  // more than five centuries
  const uint64_t rest = (tick % d) * 60000;
  const uint64_t seconds = groups * 60000 + rest / d;
  if (seconds > 18000000000ULL) return std::nullopt;
  return seconds * 1000000000ULL + (rest % d) * 1000000000ULL / d;
}

uint64_t nanosecondsToTick(uint64_t ns, uint32_t milliBpm, uint32_t ppqn) {
  uint64_t low = 0, high = uint64_t{milliBpm} * ppqn * 300000;
  while (low < high) {
    const uint64_t mid = low + (high - low) / 2;
    const auto t = tickToNanoseconds(mid, milliBpm, ppqn);
    if (!t || *t >= ns) high = mid;
    else low = mid + 1;
  }
  return low;
}

uint64_t unixToOscTime(uint64_t unixNanoseconds) {
  uint64_t seconds = unixNanoseconds / 1000000000ULL + 2208988800ULL;
  const uint64_t ns = unixNanoseconds % 1000000000ULL;
  uint64_t fraction = ((ns << 32) + 500000000ULL) / 1000000000ULL;
  seconds += fraction >> 32;
  fraction &= 0xffffffffu;
  return (seconds << 32) | fraction;
}

}  // namespace helix
