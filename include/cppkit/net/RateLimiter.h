#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace cppkit::net {

// Thread-safe token bucket. Useful for accept/request rate limiting middleware.
class TokenBucket {
 public:
  TokenBucket(double rate_per_second, double burst)
      : rate_(rate_per_second),
        burst_(burst),
        tokens_(burst),
        last_(Clock::now()) {
    if (!(rate_ > 0.0) || !(burst_ > 0.0)) {
      throw std::invalid_argument("TokenBucket requires positive rate and burst");
    }
  }

  bool try_acquire(double tokens = 1.0) {
    if (!(tokens > 0.0)) {
      return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = Clock::now();
    const double elapsed =
        std::chrono::duration<double>(now - last_).count();
    last_ = now;
    tokens_ = std::min(burst_, tokens_ + elapsed * rate_);
    if (tokens_ < tokens) {
      return false;
    }
    tokens_ -= tokens;
    return true;
  }

  double available() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = Clock::now();
    const double elapsed =
        std::chrono::duration<double>(now - last_).count();
    last_ = now;
    tokens_ = std::min(burst_, tokens_ + elapsed * rate_);
    return tokens_;
  }

  void reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    tokens_ = burst_;
    last_ = Clock::now();
  }

 private:
  using Clock = std::chrono::steady_clock;

  const double rate_;
  const double burst_;
  mutable std::mutex mutex_;
  mutable double tokens_;
  mutable Clock::time_point last_;
};

}  // namespace cppkit::net
