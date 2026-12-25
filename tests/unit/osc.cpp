#include <random>
#include <thread>

#include "../integration/fake.hpp"
#include "helix/sc/synthdef.hpp"
#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace fake;

TEST(osc, known_encoding) {
  // Example from the OSC 1.0 specification.
  const Bytes b = encodeMessage({"/foo", {int32_t{1000}, int32_t{-1}, std::string("hello"), 1.234f, 5.678f}});
  const Bytes want = {0x2f, 0x66, 0x6f, 0x6f, 0, 0, 0, 0, 0x2c, 0x69, 0x69, 0x73, 0x66, 0x66, 0, 0, 0, 0, 3, 0xe8, 0xff, 0xff, 0xff, 0xff,
                      0x68, 0x65, 0x6c, 0x6c, 0x6f, 0, 0, 0, 0x3f, 0x9d, 0xf3, 0xb6, 0x40, 0xb5, 0xb2, 0x2d};
  CHECK(b == want);
}
TEST(osc, round_trips) {
  const std::vector<OscMessage> m = {{"/a", {}}, {"/abc", {std::string(""), Bytes{1, 2, 3}, Bytes{}, int64_t{INT64_MIN}, 0.25}}, {"/n_set", {int32_t{7}, std::string("gate"), 0.0f}}};
  for (const auto& one : m) {
    const auto p = decodePacket(encodeMessage(one));
    REQUIRE(p.has_value());
    CHECK(!p->bundle && p->messages.size() == 1 && p->messages[0] == one);
  }
  const auto p = decodePacket(encodeBundle(0x123456789abcdef0ull, m));
  REQUIRE(p.has_value());
  CHECK(p->bundle && p->timeTag == 0x123456789abcdef0ull && p->messages == m);
}
TEST(osc, malformed_packets_are_rejected) {
  const Bytes good = encodeBundle(1, {{"/abc", {int32_t{1}, Bytes{1, 2, 3, 4, 5}, std::string("xyz")}}});
  for (size_t n = 0; n < good.size(); ++n)
    if (n != 16) CHECK(!decodePacket(std::span(good).first(n)).has_value());  // 16 bytes is an empty bundle
  Bytes nested = encodeMessage({"/a", {}});
  for (int i = 0; i < 40; ++i) {
    Bytes outer = encodeBundle(1, {});
    const auto n = static_cast<uint32_t>(nested.size());
    for (int s = 24; s >= 0; s -= 8) outer.push_back(static_cast<uint8_t>(n >> s));
    outer.insert(outer.end(), nested.begin(), nested.end());
    nested = outer;
  }
  CHECK(!decodePacket(nested).has_value());
}
TEST(osc, fuzz) {
  std::mt19937 rng(4);
  const Bytes seed = encodeBundle(99, {{"/s_new", {std::string("d"), int32_t{1}, Bytes(9, 7), 0.5}}, {"/x", {1.0f, int64_t{3}}}});
  for (int i = 0; i < 200000; ++i) {
    Bytes b = seed;
    for (unsigned k = 1 + rng() % 4; k > 0; --k) b[rng() % b.size()] = static_cast<uint8_t>(rng());
    if (rng() % 3 == 0) b.resize(rng() % (b.size() + 1));
    if (const auto p = decodePacket(b))
      for (const auto& m : p->messages) CHECK(decodePacket(encodeMessage(m)).has_value());
  }
}
TEST(osc, synthdef_metadata) {
  std::string error;
  const Bytes good = synthDef("glass", {"freq", "gate"});
  const auto defs = parseSynthDefs(good, error);
  REQUIRE(defs.has_value() && defs->size() == 1);
  CHECK_EQ((*defs)[0].name, std::string("glass"));
  CHECK_EQ((*defs)[0].controls, (std::vector<std::string>{"freq", "gate"}));
  CHECK(!parseSynthDefs(synthDef("glass", {"freq"}, 1), error).has_value());
  CHECK(error.find("version") != std::string::npos);
  for (size_t n = 0; n < good.size(); ++n) CHECK(!parseSynthDefs(std::span(good).first(n), error).has_value());
  Bytes extra = good;
  extra.push_back(0);
  CHECK(!parseSynthDefs(extra, error).has_value());
  std::mt19937 rng(8);
  for (int i = 0; i < 100000; ++i) {
    Bytes b = good;
    b[rng() % b.size()] = static_cast<uint8_t>(rng());
    b[rng() % b.size()] = static_cast<uint8_t>(rng());
    parseSynthDefs(b, error);
  }
}
#ifndef _WIN32
TEST(osc, udp_carries_the_largest_allowed_datagram) {
  const int s = ::socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const int size = 512 * 1024;
  setsockopt(s, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
  REQUIRE(::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
  socklen_t n = sizeof a;
  REQUIRE(::getsockname(s, reinterpret_cast<sockaddr*>(&a), &n) == 0);
  std::string error;
  auto udp = openUdp(ntohs(a.sin_port), error);
  REQUIRE(udp != nullptr);
  const Bytes big(kMaxDatagram, 0x5a);
  REQUIRE(udp->send(big));
  CHECK(!udp->send(Bytes(kMaxDatagram + 4)));
  Bytes got(70000);
  sockaddr_in from{};
  n = sizeof from;
  const auto received = ::recvfrom(s, got.data(), got.size(), 0, reinterpret_cast<sockaddr*>(&from), &n);
  CHECK_EQ(received, static_cast<ssize_t>(big.size()));
  const Bytes reply = encodeMessage({"/synced", {int32_t{5}}});
  ::sendto(s, reply.data(), reply.size(), 0, reinterpret_cast<const sockaddr*>(&from), n);
  const auto back = udp->receive(1'000'000'000);
  REQUIRE(back.has_value());
  CHECK(*back == reply);
  ::close(s);
}
#endif
