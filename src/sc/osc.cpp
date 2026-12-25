#include "helix/sc/osc.hpp"

#include <bit>
#include <cstring>

namespace helix::sc {
namespace {

void put32(Bytes& out, uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}
void put64(Bytes& out, uint64_t v) {
  put32(out, static_cast<uint32_t>(v >> 32));
  put32(out, static_cast<uint32_t>(v));
}
void putString(Bytes& out, std::string_view s) {
  s = s.substr(0, s.find('\0'));
  out.insert(out.end(), s.begin(), s.end());
  do out.push_back(0); while (out.size() % 4 != 0);
}

struct Cursor {
  std::span<const uint8_t> in;
  size_t at = 0;
  bool ok = true;
  size_t left() const { return in.size() - at; }
  uint32_t get32() {
    if (left() < 4) { ok = false; return 0; }
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | in[at++];
    return v;
  }
  uint64_t get64() {
    const uint64_t high = get32();
    return (high << 32) | get32();
  }
  std::string getString() {
    size_t end = at;
    while (end < in.size() && in[end] != 0) ++end;
    const size_t next = (end / 4 + 1) * 4;
    if (end >= in.size() || next > in.size()) { ok = false; return {}; }
    for (size_t i = end; i < next; ++i)
      if (in[i] != 0) { ok = false; return {}; }
    std::string s(in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(end));
    at = next;
    return s;
  }
};

constexpr int kMaxDepth = 8;
constexpr uint8_t kBundleTag[8] = {'#', 'b', 'u', 'n', 'd', 'l', 'e', 0};

bool decodeMessage(Cursor c, OscPacket& out) {
  OscMessage m;
  m.address = c.getString();
  if (!c.ok || m.address.empty() || m.address[0] != '/') return false;
  if (c.left() == 0) {  // some senders omit an empty type string
    out.messages.push_back(std::move(m));
    return true;
  }
  const std::string types = c.getString();
  if (!c.ok || types.empty() || types[0] != ',') return false;
  for (size_t i = 1; i < types.size(); ++i) {
    switch (types[i]) {
      case 'i': m.args.emplace_back(std::bit_cast<int32_t>(c.get32())); break;
      case 'f': m.args.emplace_back(std::bit_cast<float>(c.get32())); break;
      case 'h': m.args.emplace_back(std::bit_cast<int64_t>(c.get64())); break;
      case 'd': m.args.emplace_back(std::bit_cast<double>(c.get64())); break;
      case 's': m.args.emplace_back(c.getString()); break;
      case 'b': {
        const size_t n = c.get32();
        if (!c.ok || n > c.left() || (n + 3) / 4 * 4 > c.left()) return false;
        const auto first = c.in.begin() + static_cast<std::ptrdiff_t>(c.at);
        m.args.emplace_back(Bytes(first, first + static_cast<std::ptrdiff_t>(n)));
        c.at += (n + 3) / 4 * 4;
        break;
      }
      default: return false;
    }
    if (!c.ok) return false;
  }
  if (c.left() != 0) return false;
  out.messages.push_back(std::move(m));
  return true;
}

bool decode(std::span<const uint8_t> data, OscPacket& out, int depth) {
  if (data.empty() || data.size() % 4 != 0 || depth > kMaxDepth) return false;
  if (data.size() < 16 || std::memcmp(data.data(), kBundleTag, 8) != 0) return decodeMessage(Cursor{data}, out);
  Cursor c{data, 8};
  const uint64_t tag = c.get64();
  if (depth == 0) {
    out.timeTag = tag;
    out.bundle = true;
  }
  while (c.left() != 0) {
    const size_t n = c.get32();
    if (!c.ok || n > c.left() || !decode(data.subspan(c.at, n), out, depth + 1)) return false;
    c.at += n;
  }
  return true;
}

}  // namespace

std::optional<int32_t> OscMessage::integer(size_t i) const {
  if (i >= args.size()) return std::nullopt;
  if (const auto* v = std::get_if<int32_t>(&args[i])) return *v;
  return std::nullopt;
}
std::optional<std::string> OscMessage::string(size_t i) const {
  if (i >= args.size()) return std::nullopt;
  if (const auto* v = std::get_if<std::string>(&args[i])) return *v;
  return std::nullopt;
}

Bytes encodeMessage(const OscMessage& m) {
  Bytes out;
  putString(out, m.address);
  std::string types = ",";
  constexpr char letters[] = {'i', 'f', 's', 'b', 'h', 'd'};
  for (const OscArg& a : m.args) types += letters[a.index()];
  putString(out, types);
  for (const OscArg& a : m.args)
    std::visit([&](const auto& v) {
      using T = std::decay_t<decltype(v)>;
      if constexpr (std::is_same_v<T, int32_t> || std::is_same_v<T, float>) put32(out, std::bit_cast<uint32_t>(v));
      else if constexpr (std::is_same_v<T, int64_t> || std::is_same_v<T, double>) put64(out, std::bit_cast<uint64_t>(v));
      else if constexpr (std::is_same_v<T, std::string>) putString(out, v);
      else {
        put32(out, static_cast<uint32_t>(v.size()));
        out.insert(out.end(), v.begin(), v.end());
        while (out.size() % 4 != 0) out.push_back(0);
      }
    }, a);
  return out;
}

Bytes encodeBundle(uint64_t timeTag, const std::vector<OscMessage>& messages) {
  Bytes out(kBundleTag, kBundleTag + 8);
  put64(out, timeTag);
  for (const OscMessage& m : messages) {
    const Bytes body = encodeMessage(m);
    put32(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
  }
  return out;
}

std::optional<OscPacket> decodePacket(std::span<const uint8_t> data) {
  OscPacket out;
  if (!decode(data, out, 0)) return std::nullopt;
  return out;
}

}  // namespace helix::sc
