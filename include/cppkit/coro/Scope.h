#pragma once

#include <cppkit/coro/Runtime.h>
#include <cppkit/coro/Task.h>

#include <cassert>
#include <coroutine>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace cppkit::coro {

// Structured-concurrency scope: spawn() joins children into a group and
// join() waits for all of them. Children must finish before the Scope dies.
class Scope {
 public:
  explicit Scope(Runtime& runtime) : runtime_(runtime) {}
  ~Scope() { assert(pending_ == 0 && "Scope destroyed with live children"); }

  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

  void spawn(Task<void> task) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (closed_) {
        throw std::logic_error("Scope::spawn after join");
      }
      ++pending_;
    }

    try {
      coro::spawn(runtime_, run_child(std::move(task), this));
    } catch (...) {
      std::lock_guard<std::mutex> lock(mutex_);
      --pending_;
      throw;
    }
  }

  Task<void> join() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (joined_) {
        throw std::logic_error("Scope::join called twice");
      }
      joined_ = true;
      closed_ = true;
    }

    co_await JoinAwaiter{this};

    std::exception_ptr error;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      error = error_;
    }
    if (error) {
      std::rethrow_exception(error);
    }
  }

 private:
  static Task<void> run_child(Task<void> task, Scope* scope) {
    try {
      co_await std::move(task);
    } catch (...) {
      scope->on_error(std::current_exception());
    }
    scope->on_done();
  }

  void on_error(std::exception_ptr error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!error_) {
      error_ = std::move(error);
    }
  }

  void on_done() {
    std::coroutine_handle<> waiter;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      --pending_;
      if (pending_ == 0 && joiner_) {
        waiter = std::exchange(joiner_, {});
      }
    }
    if (waiter) {
      runtime_.post([waiter] { waiter.resume(); });
    }
  }

  struct JoinAwaiter {
    Scope* self;

    bool await_ready() {
      std::lock_guard<std::mutex> lock(self->mutex_);
      return self->pending_ == 0;
    }

    bool await_suspend(std::coroutine_handle<> handle) {
      std::lock_guard<std::mutex> lock(self->mutex_);
      if (self->pending_ == 0) {
        return false;
      }
      self->joiner_ = handle;
      return true;
    }

    void await_resume() noexcept {}
  };

  Runtime& runtime_;
  mutable std::mutex mutex_;
  std::size_t pending_ = 0;
  bool closed_ = false;
  bool joined_ = false;
  std::exception_ptr error_;
  std::coroutine_handle<> joiner_{};
};

// Runs all tasks concurrently and waits for all of them. The first
// exception is rethrown after every task has finished.
inline Task<void> when_all(Runtime& runtime, std::vector<Task<void>> tasks) {
  Scope scope(runtime);
  for (auto& task : tasks) {
    scope.spawn(std::move(task));
  }
  co_await scope.join();
}

}  // namespace cppkit::coro