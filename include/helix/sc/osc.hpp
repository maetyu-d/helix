#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace helix::sc {

using Bytes = std::vector<uint8_t>;
using OscArg = std::variant<int32_t, float, std::string, Bytes, int64_t, double>;

struct OscMessage {
  std::string address;
  std::vector<OscArg> args;
  bool operator==(const OscMessage&) const = default;
  // Lenient readers for server replies. Missing or mistyped arguments give nothing.
  std::optional<int32_t> integer(size_t i) const;
  std::optional<std::string> string(size_t i) const;
};
struct OscPacket {
  uint64_t timeTag = 1;  // NTP 32.32, 1 means immediately
  bool bundle = false;
  std::vector<OscMessage> messages;  // nested bundles are flattened in order
};

inline constexpr size_t kMaxDatagram = 60 * 1024;
inline constexpr uint64_t kImmediately = 1;
inline constexpr size_t kMaxDefinitionDatagram = 8192;  // /d_recv above this goes by path instead

Bytes encodeMessage(const OscMessage& m);
Bytes encodeBundle(uint64_t timeTag, const std::vector<OscMessage>& messages);
// Every length is checked against the datagram. Unknown type tags are rejected.
std::optional<OscPacket> decodePacket(std::span<const uint8_t> data);

}  // namespace helix::sc
