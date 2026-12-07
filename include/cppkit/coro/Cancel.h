#pragma once

#include <cppkit/coro/Runtime.h>

#include <atomic>
#include <coroutine>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <utility>

namespace cppkit::coro {

// Thrown when an operation is cancelled through its std::stop_token.
class TaskCancelled : public std::runtime_error {
 public:
  TaskCancelled() : std::runtime_error("coroutine cancelled") {}
  explicit TaskCancelled(const char* message) : std::runtime_error(message) {}
};

// Cancellation token of the Task that is currently executing on this thread.
// Empty outside a Task execution context.
std::stop_token current_cancellation_token() noexcept;

void set_current_cancellation_token(std::stop_token token) noexcept;

// Restores the previous thread-local Task token on scope exit.
class ScopedCancellationToken {
 public:
  explicit ScopedCancellationToken(std::stop_token token) noexcept
      : previous_(current_cancellation_token()) {
    set_current_cancellation_token(std::move(token));
  }

  ~ScopedCancellationToken() { set_current_cancellation_token(previous_); }

  ScopedCancellationToken(const ScopedCancellationToken&) = delete;
  ScopedCancellationToken& operator=(const ScopedCancellationToken&) = delete;

 private:
  std::stop_token previous_;
};

namespace detail {

// Shared state for one suspended coroutine. A primitive stores a pointer to a
// Waiter in its wait queue and either resolves it normally or lets the
// cancellation callback remove it. request_resume() is safe to call from any
// thread; only the first caller wins.
class Waiter : public std::enable_shared_from_this<Waiter> {
 public:
  Waiter(Runtime& runtime, std::stop_token token) noexcept
      : runtime_(runtime), token_(std::move(token)) {}

  Waiter(const Waiter&) = delete;
  Waiter& operator=(const Waiter&) = delete;

  void set_handle(std::coroutine_handle<> handle) noexcept { handle_ = handle; }
  std::coroutine_handle<> handle() const noexcept { return handle_; }
  std::stop_token token() const noexcept { return token_; }

  void mark_cancelled() noexcept { cancelled_.store(true, std::memory_order_relaxed); }
  bool cancelled() const noexcept { return cancelled_.load(std::memory_order_relaxed); }

  // Marks this waiter as abandoned by a destroyed coroutine frame. Any
  // already-posted resume is suppressed.
  void abandon() noexcept { abandoned_.store(true, std::memory_order_relaxed); }
  bool abandoned() const noexcept { return abandoned_.load(std::memory_order_relaxed); }

  // Returns true when this call claimed the resume. The actual resume is
  // posted either immediately or from arm(), whichever observes the claim.
  bool request_resume() noexcept {
    if (abandoned_.load(std::memory_order_relaxed)) {
      return false;
    }
    int expected = k_registering;
    if (state_.compare_exchange_strong(expected, k_pending)) {
      return true;
    }
    expected = k_armed;
    if (state_.compare_exchange_strong(expected, k_resumed)) {
      post_resume();
      return true;
    }
    return false;
  }

  // Called at the end of await_suspend(), after the waiter is registered.
  void arm() noexcept {
    int expected = k_registering;
    if (state_.compare_exchange_strong(expected, k_armed)) {
      return;
    }
    expected = k_pending;
    if (state_.compare_exchange_strong(expected, k_resumed)) {
      post_resume();
    }
  }

 private:
  enum State : int {
    k_registering = 0,
    k_armed = 1,
    k_pending = 2,
    k_resumed = 3,
  };

  void post_resume() noexcept {
    auto self = weak_from_this().lock();
    if (!self) {
      return;
    }
    auto handle = handle_;
    auto token = token_;
    runtime_.post([self, handle, token] {
      if (self->abandoned()) {
        return;
      }
      ScopedCancellationToken scope(token);
      handle.resume();
    });
  }

  Runtime& runtime_;
  std::stop_token token_;
  std::coroutine_handle<> handle_{};
  std::atomic<int> state_{k_registering};
  std::atomic<bool> cancelled_{false};
  std::atomic<bool> abandoned_{false};
};

// Combines a task token with a runtime shutdown token. The combined token is
// cancelled when either input is cancelled.
class CombinedStopToken {
 public:
  CombinedStopToken(std::stop_token first, std::stop_token second) {
    if (first.stop_possible()) {
      first_ = std::make_unique<std::stop_callback<RequestStop>>(first, RequestStop{&source_});
    }
    if (second.stop_possible()) {
      second_ = std::make_unique<std::stop_callback<RequestStop>>(second, RequestStop{&source_});
    }
  }

  CombinedStopToken(const CombinedStopToken&) = delete;
  CombinedStopToken& operator=(const CombinedStopToken&) = delete;

  std::stop_token token() const noexcept { return source_.get_token(); }

 private:
  struct RequestStop {
    std::stop_source* source;
    void operator()() const noexcept { source->request_stop(); }
  };

  std::stop_source source_;
  std::unique_ptr<std::stop_callback<RequestStop>> first_;
  std::unique_ptr<std::stop_callback<RequestStop>> second_;
};

}  // namespace detail
}  // namespace cppkit::coro
