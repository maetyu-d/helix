#include "helix/opcodes.hpp"

#include <array>
#include <unordered_map>

namespace helix {
namespace {
constexpr OpInfo kTable[] = {
#define HELIX_OP(id, name, spelling, sig, doc) OpInfo{id, #name, spelling, sig, doc},
#include "helix/opcodes.def"
#undef HELIX_OP
};
constexpr std::array<std::string_view, 8> kNames = {"E", "SE", "S", "SW", "W", "NW", "N", "NE"};
}  // namespace

std::span<const OpInfo> opcodeTable() { return kTable; }

const OpInfo* opcodeInfo(uint32_t id) { return id < std::size(kTable) ? &kTable[id] : nullptr; }

const OpInfo* findOpcode(std::string_view spelling) {
  static const auto map = [] {
    std::unordered_map<std::string_view, const OpInfo*> m;
    for (const auto& info : kTable)
      if (info.id != static_cast<uint16_t>(Op::Expr)) m.emplace(info.spelling, &info);
    m.emplace("STOP", &kTable[static_cast<size_t>(Op::Stop)]);
    m.emplace("\xE2\x86\x92", &kTable[static_cast<size_t>(Op::East)]);
    m.emplace("\xE2\x86\x93", &kTable[static_cast<size_t>(Op::South)]);
    m.emplace("\xE2\x86\x90", &kTable[static_cast<size_t>(Op::West)]);
    m.emplace("\xE2\x86\x91", &kTable[static_cast<size_t>(Op::North)]);
    return m;
  }();
  const auto it = map.find(spelling);
  return it == map.end() ? nullptr : it->second;
}

std::string_view directionName(int dir) { return kNames[static_cast<size_t>(dir) & 7u]; }

int parseDirection(std::string_view name) {
  for (size_t i = 0; i < kNames.size(); ++i)
    if (kNames[i] == name) return static_cast<int>(i);
  return -1;
}

int directionOf(int dx, int dy) {
  for (int d = 0; d < 8; ++d)
    if (kDx[d] == dx && kDy[d] == dy) return d;
  return 0;
}

}  // namespace helix
