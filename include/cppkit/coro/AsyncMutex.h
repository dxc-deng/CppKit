#pragma once

#include <cppkit/coro/Cancel.h>
#include <cppkit/coro/Runtime.h>
#include <cppkit/coro/Task.h>

#include <algorithm>
#include <cassert>
#include <coroutine>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <utility>

namespace cppkit::coro {

// Coroutine mutex. lock() may be cancelled with the current Task token or an
// explicit stop_token; unlock() is synchronous.
class AsyncMutex {
 public:
  explicit AsyncMutex(Runtime& runtime) : runtime_(runtime) {}

  AsyncMutex(const AsyncMutex&) = delete;
  AsyncMutex& operator=(const AsyncMutex&) = delete;

  Task<void> lock(std::stop_token token = current_cancellation_token()) {
    co_await LockAwaiter(this, token);
  }

  // Non-blocking acquisition. Returns false if the mutex is already held.
  bool try_lock() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (locked_) {
      return false;
    }
    locked_ = true;
    return true;
  }

  void unlock() {
    std::shared_ptr<detail::Waiter> next;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      assert(locked_ && "unlock without matching lock");
      if (waiters_.empty()) {
        locked_ = false;
        return;
      }
      // Ownership passes directly to the next waiter.
      next = std::move(waiters_.front());
      waiters_.pop_front();
    }
    (void)next->request_resume();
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

  struct LockAwaiter {
    LockAwaiter(AsyncMutex* owner, std::stop_token token_value)
        : self(owner),
          token(std::move(token_value)),
          waiter(std::make_shared<detail::Waiter>(self->runtime_, token)),
          stop_tokens(token, self->runtime_.stop_token()) {}

    AsyncMutex* self;
    std::stop_token token;
    std::shared_ptr<detail::Waiter> waiter;
    detail::CombinedStopToken stop_tokens;
    std::optional<std::stop_callback<std::function<void()>>> cancel_callback;

    ~LockAwaiter() {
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
      if (!self->locked_) {
        self->locked_ = true;
        return true;
      }
      return false;
    }

    bool await_suspend(std::coroutine_handle<> handle) {
      waiter->set_handle(handle);
      {
        std::lock_guard<std::mutex> lock(self->mutex_);
        if (!self->locked_) {
          self->locked_ = true;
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
  std::mutex mutex_;
  bool locked_ = false;
  std::deque<std::shared_ptr<detail::Waiter>> waiters_;
};

// RAII guard for an already-acquired AsyncMutex:
//
//   co_await mutex.lock();
//   AsyncLockGuard guard(mutex, std::adopt_lock);
class AsyncLockGuard {
 public:
  AsyncLockGuard(AsyncMutex& mutex, std::adopt_lock_t) noexcept : mutex_(&mutex) {}

  ~AsyncLockGuard() {
    if (mutex_ != nullptr) {
      mutex_->unlock();
    }
  }

  AsyncLockGuard(const AsyncLockGuard&) = delete;
  AsyncLockGuard& operator=(const AsyncLockGuard&) = delete;

  AsyncLockGuard(AsyncLockGuard&& other) noexcept
      : mutex_(std::exchange(other.mutex_, nullptr)) {}

  AsyncLockGuard& operator=(AsyncLockGuard&& other) noexcept {
    if (this != &other) {
      if (mutex_ != nullptr) {
        mutex_->unlock();
      }
      mutex_ = std::exchange(other.mutex_, nullptr);
    }
    return *this;
  }

 private:
  AsyncMutex* mutex_;
};

}  // namespace cppkit::coro
