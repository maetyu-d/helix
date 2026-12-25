#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "helix/opcodes.hpp"

namespace helix {

inline constexpr uint8_t kGrey = 36, kWhite = 37, kBlack = 38;
constexpr bool isChromatic(uint8_t colour) { return colour < 36; }
constexpr int hueOf(uint8_t colour) { return isChromatic(colour) ? colour / 3 : -1; }
constexpr int lightOf(uint8_t colour) { return isChromatic(colour) ? colour % 3 : -1; }
constexpr uint8_t chromatic(int hue, int light) { return static_cast<uint8_t>(3 * hue + light); }

struct Cell {
  uint16_t opcode = 0;
  uint8_t colour = kGrey;
  uint8_t flags = 0;  // reserved, always zero in revision 0.1
  int32_t value = 0;
  uint32_t operand = 0;  // index into the operand pool, 0 means none
  bool operator==(const Cell&) const = default;
};
constexpr bool cellAllowed(const Cell& c) {
  return (c.colour != kWhite && c.colour != kBlack) || (c.opcode == 0 && c.value == 0);
}

// Contiguous row-major storage with copy-on-write sharing. Copies are cheap and immutable to
// their readers. Only the simulation thread calls mutableData.
class Grid {
 public:
  Grid() = default;
  Grid(int32_t width, int32_t height)
      : width_(width), height_(height),
        cells_(std::make_shared<std::vector<Cell>>(static_cast<size_t>(width) * static_cast<size_t>(height))) {}
  Grid(int32_t width, int32_t height, std::vector<Cell> cells)
      : width_(width), height_(height), cells_(std::make_shared<std::vector<Cell>>(std::move(cells))) {}

  int32_t width() const { return width_; }
  int32_t height() const { return height_; }
  uint32_t size() const { return static_cast<uint32_t>(width_) * static_cast<uint32_t>(height_); }
  uint32_t index(int32_t x, int32_t y) const {
    return static_cast<uint32_t>(y) * static_cast<uint32_t>(width_) + static_cast<uint32_t>(x);
  }
  bool contains(int64_t x, int64_t y) const { return x >= 0 && y >= 0 && x < width_ && y < height_; }
  const Cell& operator[](uint32_t i) const { return (*cells_)[i]; }
  const Cell& at(int32_t x, int32_t y) const { return (*cells_)[index(x, y)]; }
  const std::vector<Cell>& cells() const { return *cells_; }
  void set(uint32_t i, const Cell& c) { mutableData()[i] = c; }

 private:
  std::vector<Cell>& mutableData() {
    if (cells_.use_count() != 1) cells_ = std::make_shared<std::vector<Cell>>(*cells_);
    std::atomic_thread_fence(std::memory_order_acquire);
    return *cells_;
  }
  int32_t width_ = 0, height_ = 0;
  std::shared_ptr<std::vector<Cell>> cells_ = std::make_shared<std::vector<Cell>>();
};

struct Rect { int32_t x = 0, y = 0, w = 0, h = 0; };

struct RegionInfo {
  uint8_t colour = kGrey;
  uint32_t first = 0;  // smallest row-major member
  uint32_t area = 0;
  int32_t minX = 0, minY = 0, maxX = 0, maxY = 0;
  uint32_t edge = 0;
  uint64_t sumX = 0, sumY = 0;
  int32_t width() const { return maxX - minX + 1; }
  int32_t height() const { return maxY - minY + 1; }
  int32_t centroidX() const { return static_cast<int32_t>(sumX / area); }
  int32_t centroidY() const { return static_cast<int32_t>(sumY / area); }
  uint64_t key() const { return (uint64_t{colour} << 32) | first; }
};

// A colour view maps a cell index to a colour and may be backed by an overlay.
struct ColourView {
  virtual ~ColourView() = default;
  virtual uint8_t colour(uint32_t index) const = 0;
};
struct CellBudget {
  virtual ~CellBudget() = default;
  virtual void charge(uint64_t cells) = 0;  // throws when exhausted
};

struct ColourChange { uint32_t index; uint8_t from, to; };

// Lazily labelled four-connected components of equal colour with hard image edges.
class RegionCache {
 public:
  RegionCache() = default;
  RegionCache(int32_t width, int32_t height) : width_(width), height_(height) {}
  const RegionInfo& query(uint32_t index, const ColourView& view, CellBudget* budget);
  // Forget every component whose membership the changes alter. The view must show the state
  // before the changes. With labelAll, unlabelled components are scanned so that their keys are
  // reported. Returns the keys of the affected components in ascending order.
  std::vector<uint64_t> invalidate(const std::vector<ColourChange>& changes, const ColourView& before,
                                   bool labelAll, CellBudget* budget);
  std::vector<uint32_t> labelledSeeds() const;  // ascending, for snapshots
  void relabel(const std::vector<uint32_t>& seeds, const ColourView& view);

 private:
  void forget(uint32_t id);
  template <class F> void neighbours(uint32_t index, F&& f) const;
  int32_t width_ = 0, height_ = 0;
  std::vector<uint32_t> labels_;  // 0 is unlabelled, otherwise component id + 1
  std::vector<RegionInfo> regions_;
  std::vector<uint32_t> free_;
};

// Pure geometry on frozen cell blocks. Results are complete rectangles in row-major order.
struct CellBlock {
  int32_t w = 0, h = 0;
  std::vector<Cell> cells;
  Cell& at(int32_t i, int32_t j) { return cells[static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i)]; }
  const Cell& at(int32_t i, int32_t j) const { return cells[static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i)]; }
};
enum class Symmetry : uint8_t { Quarter, MirrorX, MirrorY, Transpose };
int transformDirection(int dir, Symmetry s);
Cell transformCell(Cell c, Symmetry s);
CellBlock transformBlock(const CellBlock& in, Symmetry s);
CellBlock rollBlock(const CellBlock& in, int32_t dx, int32_t dy);
CellBlock invertBlock(const CellBlock& in);
CellBlock erodeBlock(const CellBlock& in);
CellBlock dilateBlock(const CellBlock& in);
CellBlock interleaveBlocks(const CellBlock& a, const CellBlock& b, bool rows);

// Branch direction pairs occupy fixed pool slots in every program.
constexpr uint32_t branchOperand(int zero, int nonzero) { return static_cast<uint32_t>(zero * 8 + nonzero + 1); }
inline constexpr uint32_t kBranchOperands = 64;
Cell branchCell(Cell base, int zero, int nonzero);  // uses _ or | for the standard pairs
bool branchPair(const Cell& c, int& zero, int& nonzero);

}  // namespace helix
