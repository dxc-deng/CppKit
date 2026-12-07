#pragma once

#include <cppkit/net/Callbacks.h>
#include <cppkit/net/TimerId.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cppkit::net {

class EventLoop;

// Timer collection ordered by deadline. It owns no file descriptor: EventLoop
// uses next_timeout_ms() as the poller timeout and calls handle_expired() after
// each poll iteration. All methods must be called from the owning EventLoop's
// thread.
class TimerQueue {
 public:
  TimerQueue(const TimerQueue&) = delete;
  TimerQueue& operator=(const TimerQueue&) = delete;
  TimerQueue(TimerQueue&&) = delete;
  TimerQueue& operator=(TimerQueue&&) = delete;

 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  explicit TimerQueue(EventLoop* loop);
  ~TimerQueue();

  // interval == 0 means a one-shot timer.
  void add_timer(uint64_t id, TimerCallback callback, TimePoint when,
                std::chrono::milliseconds interval = std::chrono::milliseconds(0));

  void cancel(uint64_t id);

  // Milliseconds until the earliest timer, capped at max_timeout_ms (< 0 means
  // no cap). Returns 0 when a timer is already due.
  int next_timeout_ms(int max_timeout_ms) const;

  // Invokes every timer whose deadline has passed.
  void handle_expired();

 private:
  struct Timer;

  using TimerPtr = std::shared_ptr<Timer>;
  using TimerKey = std::pair<TimePoint, uint64_t>;
  using TimerMap = std::map<TimerKey, TimerPtr>;

  std::vector<TimerPtr> get_expired(TimePoint now);

  EventLoop* loop_;
  TimerMap timers_;
  std::unordered_map<uint64_t, TimerPtr> active_timers_;
};

}  // namespace cppkit::net
