#pragma once

#include <cppkit/coro/Cancel.h>
#include <cppkit/coro/Runtime.h>

#include <chrono>
#include <coroutine>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <utility>

namespace cppkit::coro {

// Awaiter that resumes the coroutine after a delay or when the task/runtime
// stop token is cancelled.
class SleepAwaiter {
 public:
  SleepAwaiter(Runtime& runtime, std::chrono::milliseconds duration,
               std::stop_token token = current_cancellation_token())
      : runtime_(runtime),
        duration_(duration),
        waiter_(std::make_shared<detail::Waiter>(runtime, token)),
        stop_tokens_(token, runtime.stop_token()) {}

  SleepAwaiter(const SleepAwaiter&) = delete;
  SleepAwaiter& operator=(const SleepAwaiter&) = delete;

  ~SleepAwaiter() {
    cancel_callback_.reset();
    timer_.cancel();
    waiter_->abandon();
  }

  bool await_ready() {
    if (stop_tokens_.token().stop_requested()) {
      waiter_->mark_cancelled();
      return true;
    }
    return duration_.count() <= 0;
  }

  bool await_suspend(std::coroutine_handle<> handle) {
    waiter_->set_handle(handle);
    timer_ = runtime_.schedule_after(duration_, [waiter = waiter_] {
      (void)waiter->request_resume();
    });
    if (!timer_) {
      waiter_->mark_cancelled();
      return false;
    }

    try {
      cancel_callback_.emplace(stop_tokens_.token(), [this] {
        timer_.cancel();
        waiter_->mark_cancelled();
        (void)waiter_->request_resume();
      });
    } catch (...) {
      timer_.cancel();
      waiter_->mark_cancelled();
      return false;
    }

    waiter_->arm();
    return true;
  }

  void await_resume() {
    cancel_callback_.reset();
    if (waiter_->cancelled()) {
      throw TaskCancelled();
    }
  }

 private:
  Runtime& runtime_;
  std::chrono::milliseconds duration_;
  std::shared_ptr<detail::Waiter> waiter_;
  detail::CombinedStopToken stop_tokens_;
  std::optional<std::stop_callback<std::function<void()>>> cancel_callback_;
  TimerHandle timer_;
};

inline SleepAwaiter sleep_for(Runtime& runtime, std::chrono::milliseconds duration,
                              std::stop_token token = current_cancellation_token()) {
  return SleepAwaiter(runtime, duration, token);
}

inline SleepAwaiter sleep_for(Runtime* runtime, std::chrono::milliseconds duration,
                              std::stop_token token = current_cancellation_token()) {
  if (runtime == nullptr) {
    throw std::invalid_argument("sleep_for: Runtime is null");
  }
  return SleepAwaiter(*runtime, duration, token);
}

}  // namespace cppkit::coro
