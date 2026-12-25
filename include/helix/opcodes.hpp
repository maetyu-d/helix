#pragma once
#include <cstdint>
#include <span>
#include <string_view>

namespace helix {

enum class Op : uint16_t {
#define HELIX_OP(id, name, spelling, sig, doc) name = id,
#include "helix/opcodes.def"
#undef HELIX_OP
};

struct OpInfo {
  uint16_t id;
  std::string_view name;       // enumerator name, used in documentation
  std::string_view spelling;   // canonical source spelling
  std::string_view signature;  // see opcodes.def
  std::string_view description;
  bool requiresOperands() const { return !signature.empty() && signature.front() != '?'; }
};

std::span<const OpInfo> opcodeTable();
const OpInfo* opcodeInfo(uint32_t id);                    // null when unknown
const OpInfo* findOpcode(std::string_view spelling);      // accepts aliases such as STOP and arrows

// Directions are indexed 0..7 clockwise from east. Screen y grows south.
inline constexpr int kDx[8] = {1, 1, 0, -1, -1, -1, 0, 1};
inline constexpr int kDy[8] = {0, 1, 1, 1, 0, -1, -1, -1};
std::string_view directionName(int dir);
int parseDirection(std::string_view name);                // -1 when unknown
int directionOf(int dx, int dy);

}  // namespace helix
