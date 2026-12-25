#include <algorithm>

#include "helix/grid.hpp"

namespace helix {

template <class F>
void RegionCache::neighbours(uint32_t index, F&& f) const {
  const auto w = static_cast<uint32_t>(width_);
  const uint32_t x = index % w, y = index / w;
  if (y > 0) f(index - w);
  if (x + 1 < w) f(index + 1);
  if (y + 1 < static_cast<uint32_t>(height_)) f(index + w);
  if (x > 0) f(index - 1);
}

const RegionInfo& RegionCache::query(uint32_t index, const ColourView& view, CellBudget* budget) {
  if (labels_.empty()) labels_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_), 0);
  if (labels_[index] != 0) {
    if (budget != nullptr) budget->charge(1);
    return regions_[labels_[index] - 1];
  }
  uint32_t id;
  if (free_.empty()) {
    id = static_cast<uint32_t>(regions_.size());
    regions_.emplace_back();
  } else {
    id = free_.back();
    free_.pop_back();
  }
  RegionInfo r;
  r.colour = view.colour(index);
  r.first = index;
  const auto w = static_cast<uint32_t>(width_);
  r.minX = r.maxX = static_cast<int32_t>(index % w);
  r.minY = r.maxY = static_cast<int32_t>(index / w);
  // Each member is pushed once, so scratch space is bounded by the grid.
  std::vector<uint32_t> pending{index};
  std::vector<uint32_t> members{index};
  labels_[index] = id + 1;
  try {
    while (!pending.empty()) {
      const uint32_t c = pending.back();
      pending.pop_back();
      if (budget != nullptr) budget->charge(1);
      const auto x = static_cast<int32_t>(c % w), y = static_cast<int32_t>(c / w);
      ++r.area;
      r.first = std::min(r.first, c);
      r.minX = std::min(r.minX, x);
      r.maxX = std::max(r.maxX, x);
      r.minY = std::min(r.minY, y);
      r.maxY = std::max(r.maxY, y);
      r.sumX += static_cast<uint64_t>(x);
      r.sumY += static_cast<uint64_t>(y);
      uint32_t joined = 0;
      neighbours(c, [&](uint32_t n) {
        if (view.colour(n) != r.colour) return;
        ++joined;
        if (labels_[n] == 0) {
          labels_[n] = id + 1;
          pending.push_back(n);
          members.push_back(n);
        }
      });
      r.edge += 4 - joined;
    }
  } catch (...) {
    for (uint32_t m : members) labels_[m] = 0;
    free_.push_back(id);
    throw;
  }
  regions_[id] = r;
  return regions_[id];
}

void RegionCache::forget(uint32_t id) {
  std::vector<uint32_t> pending{regions_[id].first};
  labels_[regions_[id].first] = 0;
  while (!pending.empty()) {
    const uint32_t c = pending.back();
    pending.pop_back();
    neighbours(c, [&](uint32_t n) {
      if (labels_[n] == id + 1) {
        labels_[n] = 0;
        pending.push_back(n);
      }
    });
  }
  regions_[id].area = 0;
  free_.push_back(id);
}

std::vector<uint64_t> RegionCache::invalidate(const std::vector<ColourChange>& changes, const ColourView& before,
                                              bool labelAll, CellBudget* budget) {
  std::vector<uint32_t> ids;
  if (changes.empty() || (labels_.empty() && !labelAll)) return {};
  if (labels_.empty()) labels_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_), 0);
  const auto touch = [&](uint32_t index) {
    if (labels_[index] == 0) {
      if (!labelAll) return;
      query(index, before, budget);
    }
    ids.push_back(labels_[index] - 1);
  };
  for (const auto& change : changes) {
    touch(change.index);
    neighbours(change.index, [&](uint32_t n) {
      if (before.colour(n) == change.to) touch(n);
    });
  }
  std::sort(ids.begin(), ids.end());
  ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
  std::vector<uint64_t> keys;
  for (uint32_t id : ids) {
    keys.push_back(regions_[id].key());
    forget(id);
  }
  std::sort(keys.begin(), keys.end());
  return keys;
}

std::vector<uint32_t> RegionCache::labelledSeeds() const {
  std::vector<uint32_t> out;
  for (const auto& r : regions_)
    if (r.area != 0) out.push_back(r.first);
  std::sort(out.begin(), out.end());
  return out;
}

void RegionCache::relabel(const std::vector<uint32_t>& seeds, const ColourView& view) {
  labels_.clear();
  regions_.clear();
  free_.clear();
  for (uint32_t s : seeds) query(s, view, nullptr);
}

}  // namespace helix
