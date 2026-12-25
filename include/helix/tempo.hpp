#pragma once
#include <cstdint>
#include <optional>

namespace helix {

// Nanoseconds from the epoch to an absolute tick, or nothing when out of range.
std::optional<uint64_t> tickToNanoseconds(uint64_t tick, uint32_t milliBpm, uint32_t ppqn);
// First tick at or after a time.
uint64_t nanosecondsToTick(uint64_t ns, uint32_t milliBpm, uint32_t ppqn);
// Unix time in nanoseconds to an OSC NTP 32.32 time tag.
uint64_t unixToOscTime(uint64_t unixNanoseconds);

}  // namespace helix
