#include <random>

#include "../support.hpp"

using namespace support;

TEST(colour, C01_hue_steps) {
  Machine a = machine("walker A 0 0 E FREE", "[11.0]. [1.0]@");
  a.runUntil(1);
  CHECK_EQ(a.walker(1)->u, 2);
  Machine b = machine("walker A 0 0 E FREE", "[1.0]. [11.0]@");
  b.runUntil(1);
  CHECK_EQ(b.walker(1)->u, -2);
}
TEST(colour, C02_push_then_multiply) {
  Machine m = machine("walker A 0 0 E FREE", "[0.0]. [3.1]. [5.0]@");
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{3});
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->u, 6);
  CHECK(m.walker(1)->stack.empty());
}
TEST(colour, C03_movement_and_colour_add) {
  Machine m = machine("walker A 0 0 E RELATIVE", "[0.0]. [2.0]@");
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->u, 3);
}
TEST(colour, tie_stays_positive_before_orientation) {
  Machine a = machine("walker A 0 0 E FREE", "[0.0]. [6.0]@");
  a.runUntil(1);
  CHECK_EQ(a.walker(1)->u, 6);
  Machine b = machine("walker A 0 0 E FREE", "[6.0]INV [0.0]@");
  b.runUntil(1);
  CHECK_EQ(b.walker(1)->u, -6);
}
TEST(colour, white_bridges_and_grey_discards) {
  Machine w = machine("walker A 0 0 E FREE", "[0.0]. [white]. [4.0]@");
  w.runUntil(1);
  CHECK_EQ(w.walker(1)->u, 4);
  Machine g = machine("walker A 0 0 E FREE", "[0.0]. . [4.0]@");
  g.runUntil(1);
  CHECK_EQ(g.walker(1)->u, 0);
  Machine s = machine("walker A 0 0 E FREE", "[4.0]. [4.0]. [4.0]@");
  s.runUntil(1);
  CHECK_EQ(s.walker(1)->u, 0);
}
TEST(colour, pushed_delta_ignores_orientation) {
  Machine m = machine("walker A 0 0 E FREE", "[0.0]INV [3.1]@");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, std::vector<int32_t>{3});
}
TEST(colour, C04_region_properties) {
  Machine m = machine("walker A 1 2 E FREE",
                      ". . . . .\n. . . . .\n. [2.1]{area*1000+edge} [2.1]{cx*10+cy} [2.1]{width*10+height} @\n. [2.1]. [2.1]. [2.1]. .\n");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{6010, 22, 32}));
}
TEST(colour, regions_have_hard_edges) {
  Machine m = machine("walker A 0 0 E FREE", "[1.0]{area} . . [1.0]{area}");
  m.runUntil(0);
  m.stepInstruction();
  CHECK_EQ(m.walker(1)->stack.at(0), 1);
}
TEST(colour, region_visits_count_entries) {
  Machine m = machine("walker A 0 0 E FREE", "[1.0]. [1.0]. [1.0]{visits} [2.0]{visits*10+visits(0,0)} @");
  m.runUntil(1);
  CHECK_EQ(m.walker(1)->stack, (std::vector<int32_t>{3, 11}));
}
TEST(colour, region_visits_follow_private_edits) {
  // Recolouring (4,1), which touches nothing visited, keeps the count. Extending the visited
  // region resets it before the next landing.
  Machine keep = machine("walker A 0 0 E FREE", "[1.0]4 [1.0]1 [1.0]2 [1.0]h [1.0]{visits} @\n. . . . . .\n");
  keep.runUntil(1);
  CHECK_EQ(keep.walker(1)->stack, std::vector<int32_t>{5});
  Machine lose = machine("walker A 0 0 E FREE", "[1.0]4 [1.0]1 [1.0]1 [1.0]h [1.0]{visits} @\n. . . . . .\n");
  lose.runUntil(1);
  CHECK_EQ(lose.walker(1)->stack, std::vector<int32_t>{1});
}
TEST(colour, region_visits_survive_commit_only_when_unchanged) {
  // B recolours at tick 1 while A sleeps inside its region.
  const auto run = [](const std::string& column) {
    Machine m = machine("walker A 0 0 E FREE\nwalker B 0 2 E FREE",
                        "[1.0]. [1.0]WAIT(2) [1.0]{visits} @ . .\n. . . . . .\nWAIT(1) " + column + " 1 1 h @\n");
    m.runUntil(5);
    return m.walker(1)->stack.at(0);
  };
  CHECK_EQ(run("5"), 3);
  CHECK_EQ(run("0"), 0);
}
TEST(colour, incremental_labels_match_a_fresh_flood_fill) {
  struct View final : ColourView {
    std::vector<uint8_t> c;
    uint8_t colour(uint32_t i) const override { return c[i]; }
  } view;
  constexpr int32_t w = 13, h = 9;
  std::mt19937 rng(5);
  view.c.resize(w * h);
  for (auto& c : view.c) c = static_cast<uint8_t>(rng() % 3);
  RegionCache cache(w, h);
  for (int step = 0; step < 3000; ++step) {
    std::vector<ColourChange> changes;
    for (unsigned k = rng() % 4; k > 0; --k) {
      const uint32_t i = rng() % (w * h);
      const auto to = static_cast<uint8_t>(rng() % 3);
      if (to == view.c[i]) continue;
      bool repeated = false;
      for (const auto& c : changes) repeated = repeated || c.index == i;
      if (!repeated) changes.push_back({i, view.c[i], to});
    }
    cache.invalidate(changes, view, rng() % 2 == 0, nullptr);
    for (const auto& c : changes) view.c[c.index] = c.to;
    const uint32_t probe = rng() % (w * h);
    RegionCache fresh(w, h);
    const RegionInfo a = cache.query(probe, view, nullptr), b = fresh.query(probe, view, nullptr);
    CHECK(a.key() == b.key() && a.area == b.area && a.edge == b.edge && a.sumX == b.sumX && a.sumY == b.sumY && a.maxX == b.maxX && a.minY == b.minY);
  }
}
