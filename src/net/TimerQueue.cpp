#include <cppkit/net/TimerQueue.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/EventLoop.h>

#include <chrono>
#include <limits>
#include <utility>

namespace cppkit::net {

struct TimerQueue::Timer {
  uint64_t id = 0;
  TimerCallback callback;
  TimePoint when;
  std::chrono::milliseconds interval{0};
  bool canceled = false;
};

TimerQueue::TimerQueue(EventLoop* loop) : loop_(loop) {}

TimerQueue::~TimerQueue() = default;

void TimerQueue::add_timer(uint64_t id, TimerCallback callback, TimePoint when,
                           std::chrono::milliseconds interval) {
  loop_->assert_in_loop_thread();

  auto timer = std::make_shared<Timer>();
  timer->id = id;
  timer->callback = std::move(callback);
  timer->when = when;
  timer->interval = interval;

  const TimerKey key{when, id};
  const auto [it, inserted] = timers_.emplace(key, timer);
  if (!inserted) {
    ::cppkit::log::error("TimerQueue::add_timer duplicate timer id={}", id);
    return;
  }
  active_timers_[id] = timer;
}

void TimerQueue::cancel(uint64_t id) {
  loop_->assert_in_loop_thread();

  const auto it = active_timers_.find(id);
  if (it == active_timers_.end()) {
    return;
  }

  TimerPtr timer = it->second;
  timer->canceled = true;
  timers_.erase(TimerKey{timer->when, timer->id});
  active_timers_.erase(it);
}

int TimerQueue::next_timeout_ms(int max_timeout_ms) const {
  if (timers_.empty()) {
    return max_timeout_ms < 0 ? -1 : max_timeout_ms;
  }

  const TimePoint now = std::chrono::steady_clock::now();
  const TimePoint when = timers_.begin()->first.first;
  if (when <= now) {
    return 0;
  }

  const auto remaining = when - now;
  auto milliseconds = std::chrono::ceil<std::chrono::milliseconds>(remaining).count();
  if (milliseconds < 0) {
    milliseconds = 0;
  }
  if (max_timeout_ms >= 0 && milliseconds > max_timeout_ms) {
    return max_timeout_ms;
  }
  return static_cast<int>(milliseconds);
}

void TimerQueue::handle_expired() {
  loop_->assert_in_loop_thread();

  const TimePoint now = std::chrono::steady_clock::now();
  const std::vector<TimerPtr> expired = get_expired(now);

  for (const TimerPtr& timer : expired) {
    if (timer->canceled) {
      continue;
    }

    if (timer->interval.count() > 0) {
      TimePoint next = timer->when + timer->interval;
      if (next <= now) {
        next = now + timer->interval;
      }
      timer->when = next;
      timers_.emplace(TimerKey{next, timer->id}, timer);
      active_timers_[timer->id] = timer;
    }

    if (timer->callback) {
      timer->callback();
    }
  }
}

std::vector<TimerQueue::TimerPtr> TimerQueue::get_expired(TimePoint now) {
  std::vector<TimerPtr> expired;
  const TimerKey upper{now, std::numeric_limits<uint64_t>::max()};
  auto end = timers_.upper_bound(upper);
  for (auto it = timers_.begin(); it != end; ++it) {
    active_timers_.erase(it->second->id);
    expired.push_back(it->second);
  }
  timers_.erase(timers_.begin(), end);
  return expired;
}

}  // namespace cppkit::net
