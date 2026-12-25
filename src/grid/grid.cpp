#include "helix/grid.hpp"

namespace helix {

Cell branchCell(Cell base, int zero, int nonzero) {
  base.operand = 0;
  if (zero == 0 && nonzero == 4) base.opcode = static_cast<uint16_t>(Op::BranchHorizontal);
  else if (zero == 2 && nonzero == 6) base.opcode = static_cast<uint16_t>(Op::BranchVertical);
  else {
    base.opcode = static_cast<uint16_t>(Op::Branch);
    base.operand = branchOperand(zero, nonzero);
  }
  return base;
}

bool branchPair(const Cell& c, int& zero, int& nonzero) {
  switch (static_cast<Op>(c.opcode)) {
    case Op::BranchHorizontal: zero = 0; nonzero = 4; return true;
    case Op::BranchVertical: zero = 2; nonzero = 6; return true;
    case Op::Branch:
      zero = static_cast<int>((c.operand - 1) / 8);
      nonzero = static_cast<int>((c.operand - 1) % 8);
      return true;
    default: return false;
  }
}

}  // namespace helix
