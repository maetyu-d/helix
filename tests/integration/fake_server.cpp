#include "fake.hpp"
#include "helix/sc/synthdef.hpp"

using namespace fake;
using namespace support;

namespace {
// 120 bpm and 960 ppqn give 1.92 ticks per millisecond.
std::string song(const std::string& walkers, const std::string& rows) { return source(std::string(kInstruments) + walkers, rows); }
const std::string kLoop = song("walker A 0 0 E RELATIVE glass", "PLAY(96) FIFTH(-1) ROOT\n");  // one note each 50 ms
}  // namespace

TEST(sc, handshake_and_first_note) {
  Rig r(song("walker A 0 0 E FREE glass", "FIFTH(1) PLAY(192) @"));
  r.world.b.dropFirstStatus = 1;  // /status is safe to repeat
  REQUIRE(r.attach());
  CHECK_EQ(r.player.client()->clientId(), 3);
  CHECK_EQ(r.player.client()->group(), (3 << 26) | 1000);
  CHECK_EQ(r.player.client()->serverVersion(), std::string("scsynth 3.14.1"));
  REQUIRE(r.player.play());
  r.run(400);
  CHECK(r.player.state() == Player::State::Finished);
  const OscMessage* start = nullptr;
  uint64_t at = 0, released = 0;
  for (const auto& [t, m] : r.world.executed) {
    if (m.address == "/s_new") { start = &m; at = t; }
    if (m.address == "/n_set") released = t;
  }
  REQUIRE(start != nullptr);
  const std::vector<OscArg> want = {std::string("glass"), (3 << 26) | 1001, int32_t{1}, (3 << 26) | 1000, std::string("freq"), 660.0f,
                                    std::string("gate"), 1.0f, std::string("out"), int32_t{0},
                                    std::string("amp"), static_cast<float>(0.2 * 16384 / 65535.0), std::string("pan"), static_cast<float>(-1 + 2.0 * 32768 / 65535.0)};
  CHECK(start->args == want);
  CHECK_NEAR(static_cast<double>(released - at) / 1e6, 100.0, 0.001);
  CHECK(r.world.synths().empty());
  CHECK_EQ(r.player.late(), 0u);
  r.player.detach();
  CHECK_EQ(r.world.count("/quit"), 0);
  CHECK_EQ(r.world.count("/clearSched"), 0);
  CHECK(r.world.nodes.contains(777) && r.world.nodes.contains(1));
  CHECK(r.world.sent.back().messages[0] == (OscMessage{"/notify", {int32_t{0}}}));
}
TEST(sc, definitions_go_as_bytes_and_large_ones_by_path) {
  Rig r(kLoop);
  REQUIRE(r.attach());
  CHECK_EQ(r.world.count("/d_recv"), 2);
  CHECK_EQ(r.world.count("/d_load"), 0);
  for (const auto& s : r.world.sent)
    for (const auto& m : s.messages)
      if (m.address == "/d_recv") {
        REQUIRE(m.args.size() == 1 && m.args[0].index() == 3);
        const Bytes& b = std::get<Bytes>(m.args[0]);
        CHECK(b == synthDef("glass", {"freq", "gate", "out", "amp", "pan"}) || b == synthDef("ping", {"freq", "amp"}));
      }
  // A file that would not fit one safe datagram is loaded by its absolute path.
  std::vector<std::string> many;
  for (int i = 0; i < 900; ++i) many.push_back("c" + std::to_string(i));
  const Bytes big = synthDef("big", many);
  CHECK(big.size() > kMaxDefinitionDatagram);
  Rig::write(r.directory / "defs/big.scsyndef", big);
  Rig large(source("instrument big \"defs/big.scsyndef\" \"big\" oneshot {\n  freq c0\n}\nwalker A 0 0 E FREE big", "PLAY(96) @"));
  REQUIRE(large.attach());
  CHECK_EQ(large.world.count("/d_recv"), 0);
  REQUIRE(large.world.count("/d_load") == 1);
  for (const auto& s : large.world.sent)
    for (const auto& m : s.messages)
      if (m.address == "/d_load") CHECK(m.string(0) == (large.directory / "defs/big.scsyndef").lexically_normal().string());  // backslashes on Windows
}
TEST(sc, length_binding_sends_seconds_when_known) {
  const std::string timed = "instrument t \"defs/glass.scsyndef\" \"glass\" gated {\n  freq freq\n  gate gate\n  length pan\n}\n";
  const auto lengths = [](Rig& r) {
    std::vector<float> out;
    for (const auto& s : r.world.sent)
      for (const auto& m : s.messages)
        if (m.address == "/s_new")
          for (size_t k = 4; k + 1 < m.args.size(); k += 2)
            if (m.string(k) == "pan") out.push_back(std::get<float>(m.args[k + 1]));
    return out;
  };
  Rig r(source(timed + "walker A 0 0 E FREE t", "PLAY(192) HOLD WAIT(96) RELEASE @"));  // 192 ticks are 100 ms
  REQUIRE(r.attach());
  REQUIRE(r.player.play());
  r.run(600);
  CHECK(lengths(r) == (std::vector<float>{0.1f, -1.0f}));
  CHECK_EQ(r.world.count("/n_set"), 2);  // the releases are still sent
  // A note restarted after a pause has lost part of its length, so it is left to the release.
  Rig again(source(timed + "walker A 0 0 E FREE t", "PLAY(1920) @"));
  REQUIRE(again.attach());
  REQUIRE(again.player.play());
  again.run(100 + 300);
  again.player.pause();
  REQUIRE(again.player.play());
  again.run(200);
  CHECK(lengths(again) == (std::vector<float>{1.0f, -1.0f}));
}
TEST(sc, persistent_instrument_keeps_one_node_per_walker) {
  const std::string kept = "instrument k \"defs/glass.scsyndef\" \"glass\" persistent {\n  freq freq\n  gate gate\n  out out 0\n  param amplitude amp 0.0 1.0 65535\n}\n";
  PlayerOptions options;
  options.client.watchdog = 400 * kMs;
  Rig r(source(kept + "walker A 0 0 E FREE k\nwalker B 0 1 E FREE k", "PLAY(96) FIFTH(1) PLAY(96) WAIT(1920) FIFTH(1) PLAY(96) @\nPLAY(96) @ . . . . ."), options);
  r.world.b.endNodes = false;  // a persistent definition does not free itself at gate 0
  REQUIRE(r.attach());
  REQUIRE(r.player.play());
  r.run(100 + 180);
  CHECK_EQ(r.world.count("/s_new"), 2);  // one node each
  CHECK_EQ(r.world.synths().size(), 2u);
  CHECK_EQ(r.player.client()->started(), 3u);
  const int32_t a = (3 << 26) | 1001;
  std::vector<float> tuned, gates;
  for (const auto& [t, m] : r.world.executed)
    if (m.address == "/n_set" && m.integer(0) == a)
      for (size_t k = 1; k + 1 < m.args.size(); k += 2) {
        if (m.string(k) == "freq") tuned.push_back(std::get<float>(m.args[k + 1]));
        if (m.string(k) == "gate") gates.push_back(std::get<float>(m.args[k + 1]));
        CHECK(m.string(k) != "out");
      }
  CHECK(tuned == (std::vector<float>{660.0f}));
  CHECK(gates == (std::vector<float>{0.0f, 1.0f, 0.0f}));
  CHECK_NEAR(r.world.nodes.at(a).controls.at("amp"), 1.0, 1e-6);
  // Silent for longer than the watchdog: retired without a warning, and made again when needed.
  r.run(800);
  CHECK(r.world.synths().empty());
  CHECK(!r.reported(Code::OVERDUE));
  r.run(400);
  CHECK_EQ(r.world.count("/s_new"), 3);
  r.run(700);
  CHECK(r.player.state() == Player::State::Finished);
  CHECK(r.world.synths().empty());
}
TEST(sc, unpitched_instrument_sends_no_frequency_and_always_sounds) {
  // Row 30 of an ABSOLUTE walker is far outside 1-20000 Hz, which would silence a pitched voice.
  std::string rows;
  for (int y = 0; y < 30; ++y) rows += ".\n";
  Rig r(source("instrument drum \"defs/ping.scsyndef\" \"ping\" oneshot {\n  param amplitude amp 0.0 1.0 65535\n}\nwalker A 0 30 E ABSOLUTE drum", rows + "PLAY(96)"));
  REQUIRE(r.attach());
  REQUIRE(r.player.play());
  r.run(100 + 120);
  REQUIRE(r.world.count("/s_new") >= 2);
  for (const auto& s : r.world.sent)
    for (const auto& m : s.messages)
      if (m.address == "/s_new") CHECK(m.args == (std::vector<OscArg>{std::string("ping"), m.args[1], int32_t{1}, r.player.client()->group(), std::string("amp"), 1.0f}));
  CHECK(!r.reported(Code::FREQUENCY_RANGE));
}
TEST(sc, T02_release_precedes_start_in_one_bundle) {
  Rig r(kLoop);
  REQUIRE(r.attach());
  r.player.play();
  r.run(300);
  int shared = 0;
  for (const auto& s : r.world.sent) {
    int release = -1, start = -1;
    for (size_t i = 0; i < s.messages.size(); ++i) {
      if (s.messages[i].address == "/n_set") release = static_cast<int>(i);
      if (s.messages[i].address == "/s_new") start = static_cast<int>(i);
    }
    if (release >= 0 && start >= 0) { ++shared; CHECK(release < start); }
  }
  CHECK(shared >= 4);
}
TEST(sc, T03_partial_handshakes_refuse_playback) {
  const auto refuse = [](auto&& break_, Code code) {
    Rig r(kLoop);
    break_(r.world.b);
    CHECK(!r.attach());
    CHECK(!r.player.attached());
    CHECK(r.reported(code));
    CHECK_EQ(r.world.count("/s_new"), 0);
  };
  refuse([](Behaviour& b) { b.answerSync = false; }, Code::TIMEOUT);
  refuse([](Behaviour& b) { b.failLoad = true; }, Code::TRANSPORT);
  refuse([](Behaviour& b) { b.answerStatus = false; }, Code::TIMEOUT);
  refuse([](Behaviour& b) { b.answerNotify = false; }, Code::TIMEOUT);
  refuse([](Behaviour& b) { b.failGroup = true; }, Code::TRANSPORT);
  refuse([](Behaviour& b) { b.clientId = 32; }, Code::TRANSPORT);
}
TEST(sc, operations_time_out_after_three_seconds) {
  Rig r(kLoop);
  r.world.b.answerStatus = false;
  const uint64_t before = r.clock.now;
  CHECK(!r.attach());
  CHECK_NEAR(static_cast<double>(r.clock.now - before) / 1e9, 3.0, 0.01);
}
TEST(sc, delayed_replies_are_accepted) {
  Rig r(kLoop);
  r.world.b.replyDelay = 2500 * kMs;
  CHECK(r.attach());
}
TEST(sc, T04_pause_retires_the_group_and_leaves_foreign_nodes) {
  Rig r(kLoop);
  REQUIRE(r.attach());
  const int32_t group = r.player.client()->group();
  r.player.play();
  r.run(230);
  CHECK(!r.world.queue.empty());  // lookahead bundles are waiting on the server
  r.player.pause();
  CHECK(!r.world.nodes.contains(group));
  const auto sounding = r.world.executed.size();
  r.clock.wait(300 * kMs);
  r.world.settle();
  CHECK(r.world.synths().empty());  // late /s_new found no group
  CHECK(r.world.executed.size() > sounding);
  CHECK(r.world.nodes.contains(777) && r.world.nodes.contains(1));
  REQUIRE(r.player.play());
  CHECK(r.player.client()->group() != group);
  r.run(200);
  CHECK(!r.world.synths().empty());
}
TEST(sc, pause_returns_to_the_first_unplayed_tick) {
  Rig r(kLoop);
  REQUIRE(r.attach());
  r.player.play();
  r.run(100 + 165);  // 165 ms of sound is tick 316
  CHECK(r.player.sentTick() > 420);
  const uint64_t audible = r.player.audibleTick();
  CHECK(audible >= 310 && audible <= 330);
  r.player.pause();
  // The state equals a silent run up to the same position.
  Machine silent(r.player.machine().programPtr());
  silent.runUntil(audible);
  CHECK(silent.snapshot().serialise() == r.player.machine().snapshot().serialise());
}
TEST(sc, pausing_in_a_rest_keeps_the_musical_position) {
  Rig r(song("walker A 0 0 E FREE glass", "WAIT(1920) PLAY(10) @"));  // the note falls at 1000 ms
  REQUIRE(r.attach());
  r.player.play();
  r.run(100 + 400);
  r.player.pause();
  CHECK_NEAR(static_cast<double>(r.player.audibleTick()), 768.0, 12.0);
  r.clock.wait(5000 * kMs);
  const uint64_t again = r.clock.now;
  r.player.play();
  r.run(1000);
  uint64_t started = 0;
  for (const auto& [t, m] : r.world.executed) if (m.address == "/s_new") started = t;
  CHECK_NEAR(static_cast<double>(started - again) / 1e6, 700.0, 7.0);  // 100 ms lead and the remaining 600 ms
}
TEST(sc, resume_recreates_open_gated_voices_only) {
  Rig r(song("walker A 0 0 E FREE glass", "HOLD INST(ping) PLAY(2000) @"));
  REQUIRE(r.attach());
  r.player.play();
  r.run(300);
  CHECK_EQ(r.world.synths().size(), 2u);
  r.player.pause();
  r.world.settle();
  CHECK(r.world.synths().empty());
  r.player.play();
  r.run(200);
  REQUIRE(r.world.synths().size() == 1);
  CHECK_EQ(r.world.synths()[0]->def, std::string("glass"));
  r.run(1200);
  CHECK_EQ(r.world.synths().size(), 0u);  // the held voice still receives its release
}
TEST(sc, server_loss_freezes_until_an_explicit_reconnect) {
  Rig r(kLoop);
  REQUIRE(r.attach());
  r.player.play();
  r.run(500);
  r.world.dead = true;
  r.run(4500);
  CHECK(r.player.state() == Player::State::Stopped);
  CHECK(!r.player.attached());
  CHECK(r.reported(Code::TRANSPORT));
  CHECK(!r.player.play());
  const int32_t orphan = (3 << 26) | 1000;
  CHECK(r.world.nodes.contains(orphan));
  r.world.dead = false;
  REQUIRE(r.attach());
  CHECK(!r.world.nodes.contains(orphan));  // the lost session's own group is cleaned up
  CHECK(r.player.client()->group() > orphan);
  CHECK(r.player.play());
}
TEST(sc, group_id_collisions_are_stepped_over) {
  Rig r(kLoop);
  r.world.nodes[(3 << 26) | 1000] = {0, "group", {}, 0};
  REQUIRE(r.attach());
  CHECK(r.player.client()->group() != ((3 << 26) | 1000));
  CHECK(r.world.nodes.contains((3 << 26) | 1000));
}
TEST(sc, voice_limit_steals_releasing_voices_first) {
  PlayerOptions o;
  o.client.maxVoices = 4;
  // Each tick starts a gated voice that releases one tick later and never ends by itself.
  Rig r(song("walker A 0 0 E FREE glass", "HOLD PLAY(20) PLAY(20) PLAY(20) HOLD PLAY(20) PLAY(20) WAIT(4000) @"), o);
  r.world.b.endNodes = false;
  REQUIRE(r.attach());
  r.player.play();
  r.run(400);
  CHECK(r.reported(Code::VOICE_STOLEN));
  CHECK(r.world.peak <= 4);
  int gatesUp = 0;
  for (const auto* n : r.world.synths()) gatesUp += n->controls.at("gate") > 0;
  CHECK_EQ(gatesUp, 2);  // both held voices survived
}
TEST(sc, voice_limit_then_steals_the_oldest_active_voice) {
  PlayerOptions o;
  o.client.maxVoices = 2;
  Rig r(song("walker A 0 0 E FREE glass", "HOLD FIFTH(1) HOLD FIFTH(1) HOLD RELEASE WAIT(4000)"), o);
  REQUIRE(r.attach());
  r.player.play();
  r.run(160);
  // The release for the stolen voice is dropped, the other two are sent.
  CHECK_EQ(r.world.count("/n_free"), 1);
  CHECK_EQ(r.world.count("/n_set"), 2);
  CHECK_EQ(r.player.client()->started(), 3u);
}
TEST(sc, watchdog_frees_overdue_voices) {
  PlayerOptions o;
  o.client.watchdog = 200 * kMs;
  Rig r(song("walker A 0 0 E FREE glass\nwalker B 0 1 E FREE ping", "PLAY(10) @\nPLAY(10) @\n"), o);
  r.world.b.endNodes = false;
  REQUIRE(r.attach());
  r.player.play();
  r.run(250);
  CHECK_EQ(r.world.synths().size(), 2u);
  r.run(250);
  CHECK(r.reported(Code::OVERDUE));
  CHECK(r.world.synths().empty());
  CHECK(r.player.state() == Player::State::Finished);
}
TEST(sc, stale_and_foreign_node_ends_are_ignored) {
  Rig r(song("walker A 0 0 E FREE glass", "HOLD WAIT(4000) @"));
  REQUIRE(r.attach());
  r.player.play();
  r.run(200);
  const size_t voices = r.player.client()->voiceCount();
  CHECK_EQ(voices, 1u);
  for (int32_t id : {777, 1, 0, -5, (3 << 26) | 999, INT32_MAX}) r.world.reply({"/n_end", {id}});
  r.world.reply({"/n_end", {}});
  r.world.reply({"/n_end", {std::string("odd")}});
  r.run(50);
  CHECK_EQ(r.player.client()->voiceCount(), 1u);
  // A pause starts a new generation. Ends for the old nodes must not touch it.
  const int32_t old = (3 << 26) | 1001;
  r.player.pause();
  r.player.play();
  r.run(150);
  r.world.reply({"/n_end", {old}});
  r.run(20);
  CHECK_EQ(r.player.client()->voiceCount(), 1u);
}
TEST(sc, out_of_order_node_end_drops_later_commands) {
  Rig r(song("walker A 0 0 E FREE glass", "HOLD WAIT(960) SEND(amplitude,0) RELEASE WAIT(4000) @"));
  REQUIRE(r.attach());
  r.player.play();
  r.run(200);
  r.world.remove((3 << 26) | 1001);  // the synth ended early
  r.run(600);
  CHECK_EQ(r.world.count("/n_set"), 0);
}
TEST(sc, late_bundles_are_sent_immediately_and_reported) {
  Rig r(kLoop);
  REQUIRE(r.attach());
  r.player.play();
  r.run(200);
  r.clock.wait(400 * kMs);  // the host stalled
  r.player.poll();
  CHECK(r.reported(Code::LATE));
  CHECK(r.player.late() > 0);
  bool immediate = false;
  for (const auto& s : r.world.sent) immediate = immediate || s.timeTag == kImmediately;
  CHECK(immediate);
}
TEST(sc, edits_during_lookahead_wait_for_the_next_unsubmitted_tick) {
  Rig r(song("walker A 0 0 E FREE glass", "PLAY(10) . .\n"));
  REQUIRE(r.attach());
  r.player.play();
  r.run(200);
  const uint64_t sent = r.player.sentTick();
  Diagnostic e;
  const auto tick = r.player.queueEdit(1, 0, "FIFTH(1)", e);
  REQUIRE(tick.has_value());
  CHECK(*tick >= sent);
  CHECK(r.player.audibleTick() < *tick);
  r.run(30);
  CHECK(r.player.sentTick() > *tick);
  // Pausing before the edit becomes audible keeps it queued at its logged tick.
  r.player.pause();
  const auto& s = r.player.machine().state();
  CHECK(s.published <= *tick);
  REQUIRE(s.edits.size() == 1);
  CHECK_EQ(s.edits[0].tick, *tick);
  r.player.play();
  r.run(300);
  CHECK_EQ(r.player.machine().spell(r.player.machine().state().grid.at(1, 0)), std::string("FIFTH(1)"));
}
TEST(sc, breakpoint_plays_out_and_stops_before_the_fetch) {
  Rig r(song("walker A 0 0 E FREE glass", "PLAY(10) 5 $ .\n"));
  REQUIRE(r.attach());
  r.player.setBreakpoint([](const Walker& w) { return w.x == 1 && w.eventCount >= 5; });
  r.player.play();
  r.run(500);
  CHECK(r.player.state() == Player::State::Stopped);
  CHECK(r.player.brokeOnBreakpoint());
  CHECK_EQ(r.player.machine().walker(1)->x, 1);
  CHECK(r.player.machine().walker(1)->stack.empty());
  CHECK(r.world.synths().empty());
  const uint64_t n = r.player.machine().walker(1)->eventCount;
  r.player.play();  // bypasses the same breakpoint once
  r.run(300);
  CHECK_EQ(r.player.machine().walker(1)->eventCount, n + 1);
}
TEST(sc, faults_and_limits_release_owned_nodes) {
  Rig r(song("walker A 0 0 E FREE glass\nwalker B 0 1 E FREE", "HOLD WAIT(200) WAIT(5000) @\nWAIT(300) v . .\n. ^ . .\n"));
  REQUIRE(r.attach());
  r.player.play();
  r.run(500);  // B spins at tick 300 and hits the instruction limit
  CHECK(r.reported(Code::LIMIT_INSTRUCTIONS));
  CHECK(r.world.synths().empty());
  CHECK(r.player.state() == Player::State::Finished);
}
TEST(sc, oversized_ticks_are_rejected_before_sending) {
  std::string rows;
  for (int y = 0; y < 100; ++y) rows += "HOLD HOLD HOLD HOLD HOLD HOLD HOLD HOLD HOLD HOLD WAIT(9000)\n";
  std::string walkers;
  for (int y = 0; y < 100; ++y) walkers += "walker W" + std::to_string(y) + " 0 " + std::to_string(y) + " E FREE glass\n";
  Rig r(song(walkers, rows));
  REQUIRE(r.attach());
  r.player.play();
  r.run(200);
  CHECK_EQ(r.world.count("/s_new"), 0);
  CHECK(r.player.state() == Player::State::Stopped);
}
TEST(sc, silent_player_needs_no_server) {
  Rig r(kLoop);
  REQUIRE(r.player.play());
  r.run(1000);
  CHECK(r.player.sentTick() > 1800);
  CHECK(r.world.sent.empty());
  r.player.pause();
  CHECK(r.player.stepInstruction());
}
TEST(sc, assets_are_validated) {
  const auto directory = Rig::prepare();
  const auto check = [&](const std::string& path, const std::string& name, const std::string& control) {
    return checkAssets(*build("helix 0.1\nsize 1 1\ninstrument i \"" + path + "\" \"" + name + "\" oneshot {\nfreq " + control + "\n}\nwalker A 0 0 E FREE\ngrid {\n.\n}\n"), directory).size();
  };
  CHECK_EQ(check("defs/ping.scsyndef", "ping", "freq"), 0u);
  CHECK_EQ(check("defs/ping.scsyndef", "pong", "freq"), 1u);
  CHECK_EQ(check("defs/ping.scsyndef", "ping", "pitch"), 1u);
  CHECK_EQ(check("defs/none.scsyndef", "ping", "freq"), 1u);
}
