// Opt-in check against a real scsynth. It makes sound, so it only runs when HELIX_LIVE_PORT names
// the UDP port of a server on 127.0.0.1 that you started for the purpose.
#include <cstdlib>
#include <iostream>

#include "../support.hpp"
#include "helix/sc/player.hpp"

using namespace helix;

TEST(live, scsynth_starts_and_ends_every_note_on_time) {
  const char* port = std::getenv("HELIX_LIVE_PORT");
  if (port == nullptr || *port == '\0') {
    std::cout << "    skipped, set HELIX_LIVE_PORT to run it\n";
    return;
  }
  const auto program = support::build(
      "helix 0.1\nsize 9 1\nroot 220.0\n"
      "instrument sine \"helix_live_test.scsyndef\" \"helix_live_test\" gated {\n  freq freq\n  gate gate\n  out out 0\n"
      "  param amplitude amp 0.0 0.1 32768\n}\nwalker A 0 0 E RELATIVE sine\n"
      "grid {\n  PLAY(240) PLAY(240) PLAY(240) PLAY(240) PLAY(240) PLAY(240) PLAY(240) PLAY(240) @\n}\n");
  std::vector<Diagnostic> reports;
  sc::LiveOptions options;
  options.port = static_cast<uint16_t>(std::atoi(port));
  options.documentDirectory = HELIX_SOURCE_DIR "/examples/live";
  options.report = [&](const Diagnostic& d) { reports.push_back(d); };
  const sc::LiveResult r = sc::playLive(program, options);
  for (const auto& d : reports) std::cout << "    " << d.message << "\n";
  std::cout << "    " << r.serverVersion << ": started " << r.started << ", ended " << r.ended << ", late " << r.late << "\n";
  CHECK(r.transportOk);
  CHECK(r.runtimeOk);
  CHECK_EQ(r.reason, std::string("finished"));
  CHECK_EQ(r.started, 8u);
  CHECK_EQ(r.ended, 8u);  // each note freed itself after its release
  CHECK_EQ(r.late, 0u);
  CHECK(reports.empty());
}
