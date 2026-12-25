#pragma once
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>

#include "helix/sc/osc.hpp"

namespace helix::sc {

// One bound reply socket for a session. Not thread safe.
class Transport {
 public:
  virtual ~Transport() = default;
  virtual bool send(std::span<const uint8_t> datagram) = 0;
  // Waits up to the timeout for one datagram.
  virtual std::optional<Bytes> receive(uint64_t timeoutNanoseconds) = 0;
};

class Clock {
 public:
  virtual ~Clock() = default;
  virtual uint64_t steady() = 0;  // nanoseconds, monotonic
  virtual uint64_t system() = 0;  // Unix nanoseconds
  virtual void wait(uint64_t nanoseconds) = 0;
  virtual void wake() {}          // ends a wait early, callable from any thread
};

class SystemClock final : public Clock {
 public:
  uint64_t steady() override;
  uint64_t system() override;
  void wait(uint64_t nanoseconds) override;
  void wake() override;

 private:
  std::mutex mutex_;
  std::condition_variable condition_;
  bool woken_ = false;
};

// Loopback UDP. Returns null and sets error when the socket cannot be opened.
std::unique_ptr<Transport> openUdp(uint16_t port, std::string& error);

}  // namespace helix::sc
