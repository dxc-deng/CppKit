#pragma once

#include <cppkit/coro/Cancel.h>
#include <cppkit/coro/Runtime.h>
#include <cppkit/coro/Task.h>

#include <algorithm>
#include <coroutine>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <utility>
#include <vector>

namespace cppkit::coro {

// Coroutine counting semaphore. acquire() may be cancelled with the current
// Task token or an explicit stop_token.
class Semaphore {
 public:
  Semaphore(Runtime& runtime, std::ptrdiff_t initial_count)
      : runtime_(runtime), count_(initial_count), capacity_(initial_count) {
    if (initial_count < 0) {
      throw std::invalid_argument("Semaphore initial count must be non-negative");
    }
  }

  Semaphore(const Semaphore&) = delete;
  Semaphore& operator=(const Semaphore&) = delete;

  Task<void> acquire(std::stop_token token = current_cancellation_token()) {
    co_await AcquireAwaiter(this, token);
  }

  // Non-blocking acquisition. Returns false when no permit is available.
  bool try_acquire() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (count_ <= 0) {
      return false;
    }
    --count_;
    return true;
  }

  std::ptrdiff_t count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_;
  }

  // Initial permit count passed to the constructor.
  std::ptrdiff_t capacity() const noexcept { return capacity_; }

  void release(std::ptrdiff_t count = 1) {
    if (count <= 0) {
      throw std::invalid_argument("Semaphore::release count must be positive");
    }

    std::vector<std::shared_ptr<detail::Waiter>> resume;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      count_ += count;
      while (count_ > 0 && !waiters_.empty()) {
        resume.push_back(std::move(waiters_.front()));
        waiters_.pop_front();
        --count_;
      }
    }

    for (const auto& waiter : resume) {
      (void)waiter->request_resume();
    }
  }

 private:
  void cancel_waiter(const std::shared_ptr<detail::Waiter>& waiter) {
    bool removed = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = std::find(waiters_.begin(), waiters_.end(), waiter);
      if (it != waiters_.end()) {
        waiters_.erase(it);
        removed = true;
      }
    }
    if (removed) {
      waiter->mark_cancelled();
      (void)waiter->request_resume();
    }
  }

  void remove_waiter(const std::shared_ptr<detail::Waiter>& waiter) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find(waiters_.begin(), waiters_.end(), waiter);
    if (it != waiters_.end()) {
      waiters_.erase(it);
    }
  }

  struct AcquireAwaiter {
    AcquireAwaiter(Semaphore* owner, std::stop_token token_value)
        : self(owner),
          token(std::move(token_value)),
          waiter(std::make_shared<detail::Waiter>(self->runtime_, token)),
          stop_tokens(token, self->runtime_.stop_token()) {}

    Semaphore* self;
    std::stop_token token;
    std::shared_ptr<detail::Waiter> waiter;
    detail::CombinedStopToken stop_tokens;
    std::optional<std::stop_callback<std::function<void()>>> cancel_callback;

    ~AcquireAwaiter() {
      cancel_callback.reset();
      self->remove_waiter(waiter);
      waiter->abandon();
    }

    bool await_ready() {
      if (stop_tokens.token().stop_requested()) {
        waiter->mark_cancelled();
        return true;
      }
      std::lock_guard<std::mutex> lock(self->mutex_);
      if (self->count_ > 0) {
        --self->count_;
        return true;
      }
      return false;
    }

    bool await_suspend(std::coroutine_handle<> handle) {
      waiter->set_handle(handle);
      {
        std::lock_guard<std::mutex> lock(self->mutex_);
        if (self->count_ > 0) {
          --self->count_;
          return false;
        }
        self->waiters_.push_back(waiter);
      }

      try {
        cancel_callback.emplace(stop_tokens.token(),
                                [this] { self->cancel_waiter(waiter); });
      } catch (...) {
        self->remove_waiter(waiter);
        throw;
      }

      waiter->arm();
      return true;
    }

    void await_resume() {
      cancel_callback.reset();
      if (waiter->cancelled()) {
        throw TaskCancelled();
      }
    }
  };

  Runtime& runtime_;
  mutable std::mutex mutex_;
  std::ptrdiff_t count_;
  std::ptrdiff_t capacity_;
  std::deque<std::shared_ptr<detail::Waiter>> waiters_;
};

}  // namespace cppkit::coro
