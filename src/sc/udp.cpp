#include <chrono>
#include <cstring>

#include "helix/sc/transport.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace helix::sc {
namespace {

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kBad = INVALID_SOCKET;
void closeSocket(Socket s) { closesocket(s); }
int pollOne(WSAPOLLFD* p, int ms) { return WSAPoll(p, 1, ms); }
using PollFd = WSAPOLLFD;
struct Library {
  Library() { WSADATA d; ok = WSAStartup(MAKEWORD(2, 2), &d) == 0; }
  ~Library() { if (ok) WSACleanup(); }
  bool ok = false;
};
bool startLibrary() { static Library l; return l.ok; }
#else
using Socket = int;
constexpr Socket kBad = -1;
void closeSocket(Socket s) { ::close(s); }
int pollOne(pollfd* p, int ms) { return ::poll(p, 1, ms); }
using PollFd = pollfd;
bool startLibrary() { return true; }
#endif

class Udp final : public Transport {
 public:
  Udp(Socket s) : socket_(s) {}
  ~Udp() override { closeSocket(socket_); }
  Udp(const Udp&) = delete;
  Udp& operator=(const Udp&) = delete;

  bool send(std::span<const uint8_t> d) override {
    if (d.size() > kMaxDatagram) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
#ifdef _WIN32
      const auto n = ::send(socket_, reinterpret_cast<const char*>(d.data()), static_cast<int>(d.size()), 0);
#else
      const auto n = ::send(socket_, d.data(), d.size(), 0);
#endif
      if (n >= 0) return static_cast<size_t>(n) == d.size();
      // A connected UDP socket first reports an earlier refusal. The datagram itself was not
      // sent in that case, so exactly one further attempt cannot duplicate it.
#ifndef _WIN32
      if (errno != ECONNREFUSED && errno != EINTR) return false;
#endif
    }
    return false;
  }

  std::optional<Bytes> receive(uint64_t timeout) override {
    PollFd p{};
    p.fd = socket_;
    p.events = POLLIN;
    if (pollOne(&p, static_cast<int>((timeout + 999999) / 1000000)) <= 0) return std::nullopt;
    Bytes data(65536);
#ifdef _WIN32
    const auto n = ::recv(socket_, reinterpret_cast<char*>(data.data()), static_cast<int>(data.size()), 0);
#else
    const auto n = ::recv(socket_, data.data(), data.size(), 0);
#endif
    if (n <= 0) return std::nullopt;
    data.resize(static_cast<size_t>(n));
    return data;
  }

 private:
  Socket socket_;
};

}  // namespace

std::unique_ptr<Transport> openUdp(uint16_t port, std::string& error) {
  if (!startLibrary()) { error = "the socket library is unavailable"; return nullptr; }
  const Socket s = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (s == kBad) { error = "cannot create a UDP socket"; return nullptr; }
  auto udp = std::make_unique<Udp>(s);
  const int size = 256 * 1024;  // macOS otherwise limits datagrams to 9216 bytes
  setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&size), sizeof size);
  setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&size), sizeof size);
  sockaddr_in local{};
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  sockaddr_in remote = local;
  remote.sin_port = htons(port);
  if (::bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof local) != 0 ||
      ::connect(s, reinterpret_cast<const sockaddr*>(&remote), sizeof remote) != 0) {
    error = "cannot bind a loopback UDP socket";
    return nullptr;
  }
  return udp;
}

uint64_t SystemClock::steady() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
uint64_t SystemClock::system() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}
void SystemClock::wait(uint64_t ns) {
  std::unique_lock lock(mutex_);
  condition_.wait_for(lock, std::chrono::nanoseconds(ns), [this] { return woken_; });
  woken_ = false;
}
void SystemClock::wake() {
  { const std::lock_guard lock(mutex_); woken_ = true; }
  condition_.notify_one();
}

}  // namespace helix::sc
