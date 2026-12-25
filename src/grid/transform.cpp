#include "helix/arith.hpp"
#include "helix/grid.hpp"

namespace helix {

int transformDirection(int dir, Symmetry s) {
  switch (s) {
    case Symmetry::Quarter: return (dir + 2) & 7;
    case Symmetry::MirrorX: return (12 - dir) & 7;
    case Symmetry::MirrorY: return (8 - dir) & 7;
    case Symmetry::Transpose: return (10 - dir) & 7;
  }
  return dir;
}

Cell transformCell(Cell c, Symmetry s) {
  if (c.opcode >= static_cast<uint16_t>(Op::East) && c.opcode <= static_cast<uint16_t>(Op::NorthEast)) {
    c.opcode = static_cast<uint16_t>(transformDirection(c.opcode - 1, s) + 1);
    return c;
  }
  const auto to = [&](Op op) { c.opcode = static_cast<uint16_t>(op); };
  switch (static_cast<Op>(c.opcode)) {
    // Conjugating a diagonal reflection swaps it unless the map is itself diagonal.
    case Op::Slash:
      if (s != Symmetry::Transpose) to(Op::Backslash);
      break;
    case Op::Backslash:
      if (s != Symmetry::Transpose) to(Op::Slash);
      break;
    case Op::TurnRight:
      if (s != Symmetry::Quarter) to(Op::TurnLeft);
      break;
    case Op::TurnLeft:
      if (s != Symmetry::Quarter) to(Op::TurnRight);
      break;
    default: {
      int zero = 0, nonzero = 0;
      if (branchPair(c, zero, nonzero)) return branchCell(c, transformDirection(zero, s), transformDirection(nonzero, s));
    }
  }
  return c;
}

CellBlock transformBlock(const CellBlock& in, Symmetry s) {
  const bool swaps = s == Symmetry::Quarter || s == Symmetry::Transpose;
  CellBlock out{swaps ? in.h : in.w, swaps ? in.w : in.h, std::vector<Cell>(in.cells.size())};
  for (int32_t j = 0; j < in.h; ++j)
    for (int32_t i = 0; i < in.w; ++i) {
      const Cell c = transformCell(in.at(i, j), s);
      switch (s) {
        case Symmetry::Quarter: out.at(in.h - 1 - j, i) = c; break;
        case Symmetry::MirrorX: out.at(in.w - 1 - i, j) = c; break;
        case Symmetry::MirrorY: out.at(i, in.h - 1 - j) = c; break;
        case Symmetry::Transpose: out.at(j, i) = c; break;
      }
    }
  return out;
}

CellBlock rollBlock(const CellBlock& in, int32_t dx, int32_t dy) {
  CellBlock out = in;
  for (int32_t j = 0; j < in.h; ++j)
    for (int32_t i = 0; i < in.w; ++i)
      out.at(static_cast<int32_t>(floorMod(int64_t{i} + dx, in.w)),
             static_cast<int32_t>(floorMod(int64_t{j} + dy, in.h))) = in.at(i, j);
  return out;
}

CellBlock invertBlock(const CellBlock& in) {
  CellBlock out = in;
  for (Cell& c : out.cells)
    if (isChromatic(c.colour)) c.colour = chromatic(11 - hueOf(c.colour), 2 - lightOf(c.colour));
  return out;
}

namespace {
constexpr int kNorthEastSouthWest[4] = {6, 0, 2, 4};
}

CellBlock erodeBlock(const CellBlock& in) {
  CellBlock out = in;
  for (int32_t j = 0; j < in.h; ++j)
    for (int32_t i = 0; i < in.w; ++i) {
      if (!isChromatic(in.at(i, j).colour)) continue;
      for (int d : kNorthEastSouthWest) {
        const int32_t x = i + kDx[d], y = j + kDy[d];
        const bool inside = x >= 0 && y >= 0 && x < in.w && y < in.h;
        if (!inside || !isChromatic(in.at(x, y).colour)) out.at(i, j) = Cell{};
      }
    }
  return out;
}

CellBlock dilateBlock(const CellBlock& in) {
  CellBlock out = in;
  for (int32_t j = 0; j < in.h; ++j)
    for (int32_t i = 0; i < in.w; ++i) {
      if (in.at(i, j).colour != kGrey) continue;
      for (int d : kNorthEastSouthWest) {
        const int32_t x = i + kDx[d], y = j + kDy[d];
        if (x < 0 || y < 0 || x >= in.w || y >= in.h || !isChromatic(in.at(x, y).colour)) continue;
        out.at(i, j) = in.at(x, y);
        break;
      }
    }
  return out;
}

CellBlock interleaveBlocks(const CellBlock& a, const CellBlock& b, bool rows) {
  CellBlock out{rows ? a.w : a.w * 2, rows ? a.h * 2 : a.h, std::vector<Cell>(a.cells.size() * 2)};
  for (int32_t j = 0; j < a.h; ++j)
    for (int32_t i = 0; i < a.w; ++i) {
      out.at(rows ? i : 2 * i, rows ? 2 * j : j) = a.at(i, j);
      out.at(rows ? i : 2 * i + 1, rows ? 2 * j + 1 : j) = b.at(i, j);
    }
  return out;
}

}  // namespace helix
