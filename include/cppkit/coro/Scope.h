#pragma once

#include <cppkit/coro/Runtime.h>
#include <cppkit/coro/Task.h>

#include <cassert>
#include <coroutine>
#include <cstddef>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace cppkit::coro {

// Structured-concurrency scope: spawn() joins children into a group and
// join() waits for all of them. Children must finish before the Scope dies.
class Scope {
 public:
  explicit Scope(Runtime& runtime) : runtime_(runtime) {
    const std::stop_token parent = current_cancellation_token();
    if (parent.stop_possible()) {
      try {
        parent_callback_.emplace(parent, [this] { cancel(); });
      } catch (...) {
        // Parent cancellation is best-effort if the callback allocation fails.
      }
    }
  }

  ~Scope() { assert(pending_ == 0 && "Scope destroyed with live children"); }

  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

  // Requests cancellation on every child spawned by this scope. Children that
  // observe their stop token unwind with TaskCancelled.
  void cancel() {
    std::lock_guard<std::mutex> lock(mutex_);
    canceled_ = true;
    for (auto& handle : handles_) {
      handle.cancel();
    }
  }

  void spawn(Task<void> task) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (closed_) {
        throw std::logic_error("Scope::spawn after join");
      }
      ++pending_;
    }

    try {
      auto handle = coro::spawn(runtime_, run_child(std::move(task), this));
      std::lock_guard<std::mutex> lock(mutex_);
      handles_.push_back(std::move(handle));
      if (canceled_) {
        handles_.back().cancel();
      }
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
    } catch (const TaskCancelled&) {
      // Cancellation is an expected outcome of Scope::cancel().
    } catch (...) {
      scope->on_error(std::current_exception());
    }
    scope->on_done();
  }

  void on_error(std::exception_ptr error) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!error_) {
        error_ = std::move(error);
      }
    }
    // Structured concurrency: the first failure cancels the remaining children.
    cancel();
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
  bool canceled_ = false;
  std::exception_ptr error_;
  std::coroutine_handle<> joiner_{};
  std::vector<TaskHandle<void>> handles_;
  std::optional<std::stop_callback<std::function<void()>>> parent_callback_;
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

inline Task<void> when_all(Runtime&) { co_return; }

template <typename... Rest>
  requires (std::is_same_v<Rest, Task<void>> && ...)
Task<void> when_all(Runtime& runtime, Task<void> first, Rest... rest) {
  std::vector<Task<void>> tasks;
  tasks.reserve(1 + sizeof...(rest));
  tasks.push_back(std::move(first));
  (tasks.push_back(std::move(rest)), ...);
  co_await when_all(runtime, std::move(tasks));
}

namespace detail {

template <typename... Ts, std::size_t... I>
Task<std::tuple<Ts...>> collect_handles(std::tuple<TaskHandle<Ts>...> handles,
                                        std::index_sequence<I...>) {
  co_return std::tuple<Ts...>{co_await std::get<I>(handles)...};
}

}  // namespace detail

// Concurrently runs typed tasks and returns their values as a tuple.
template <typename... Ts>
  requires (sizeof...(Ts) > 0 && ((!std::is_void_v<Ts>) && ...))
Task<std::tuple<Ts...>> when_all(Runtime& runtime, Task<Ts>... tasks) {
  auto handles = std::make_tuple(spawn(runtime, std::move(tasks))...);
  co_return co_await detail::collect_handles(std::move(handles),
                                             std::index_sequence_for<Ts...>{});
}

}  // namespace cppkit::coro