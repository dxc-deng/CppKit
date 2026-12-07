#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <stop_token>
#include <utility>

namespace cppkit::coro {

// Handle for canceling a scheduled timer. Moving is allowed; copying is not.
class TimerHandle {
 public:
  TimerHandle() = default;
  explicit TimerHandle(std::function<void()> cancel) : cancel_(std::move(cancel)) {}

  TimerHandle(TimerHandle&&) noexcept = default;
  TimerHandle& operator=(TimerHandle&&) noexcept = default;
  TimerHandle(const TimerHandle&) = delete;
  TimerHandle& operator=(const TimerHandle&) = delete;

  ~TimerHandle() = default;

  explicit operator bool() const noexcept { return static_cast<bool>(cancel_); }
  bool valid() const noexcept { return static_cast<bool>(cancel_); }

  void cancel() {
    if (cancel_) {
      auto cancel = std::move(cancel_);
      cancel();
    }
  }

 private:
  std::function<void()> cancel_;
};

// Execution and timing interface used by Task/spawn/sleep and async
// primitives. EventLoop implements it in the net module; ThreadPoolRuntime
// provides a standalone implementation in this module.
class Runtime {
 public:
  using Functor = std::move_only_function<void()>;

  virtual ~Runtime() = default;

  // Schedules a functor on the runtime. Must be safe to call from any thread.
  // Returns false when the runtime no longer accepts work.
  virtual bool post(Functor functor) = 0;

  // Schedules a functor after a delay. Must be safe to call from any thread.
  // Returns an empty handle when the runtime no longer accepts timers.
  virtual TimerHandle schedule_after(std::chrono::milliseconds delay, Functor functor) = 0;

  // True when called from a runtime execution thread.
  virtual bool is_in_runtime_thread() const noexcept = 0;

  // Cancelled when the runtime starts shutting down. Async primitives combine
  // this token with the current Task token.
  virtual std::stop_token stop_token() const noexcept = 0;
};

}  // namespace cppkit::coro