#pragma once

#include <cppkit/coro/Runtime.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>

#include <chrono>
#include <coroutine>
#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <utility>
#include <vector>

namespace cppkit::coro {
namespace detail {

struct WhenAnyState {
  std::mutex mutex;
  std::optional<std::size_t> index;
  std::exception_ptr error;
  std::coroutine_handle<> waiter;
  std::vector<std::shared_ptr<std::stop_source>> sources;
  bool cancel_losers = false;
};

inline Task<void> watch_any(Runtime& runtime, Task<void> task,
                            std::shared_ptr<WhenAnyState> state, std::size_t index) {
  std::exception_ptr error;
  try {
    co_await std::move(task);
  } catch (...) {
    error = std::current_exception();
  }

  std::coroutine_handle<> waiter;
  bool first = false;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    if (!state->index.has_value()) {
      state->index = index;
      state->error = error;
      waiter = std::exchange(state->waiter, {});
      first = true;
    }
  }

  if (!first) {
    co_return;
  }

  if (state->cancel_losers) {
    for (std::size_t i = 0; i < state->sources.size(); ++i) {
      if (i != index && state->sources[i]) {
        (void)state->sources[i]->request_stop();
      }
    }
  }

  if (waiter) {
    (void)runtime.post([waiter] { waiter.resume(); });
  }
}

struct WhenAnyAwaiter {
  std::shared_ptr<WhenAnyState> state;

  bool await_ready() {
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->index.has_value();
  }

  bool await_suspend(std::coroutine_handle<> handle) {
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->index.has_value()) {
      return false;
    }
    state->waiter = handle;
    return true;
  }

  void await_resume() noexcept {}
};

inline Task<std::size_t> when_any_impl(Runtime& runtime, std::vector<Task<void>> tasks,
                                       bool cancel_losers) {
  if (tasks.empty()) {
    throw std::invalid_argument("when_any requires at least one task");
  }

  auto state = std::make_shared<WhenAnyState>();
  state->cancel_losers = cancel_losers;
  state->sources.reserve(tasks.size());
  for (const auto& task : tasks) {
    state->sources.push_back(task.stop_source());
  }

  for (std::size_t i = 0; i < tasks.size(); ++i) {
    (void)spawn(runtime, watch_any(runtime, std::move(tasks[i]), state, i));
  }

  co_await WhenAnyAwaiter{state};

  std::size_t index = 0;
  std::exception_ptr error;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    index = *state->index;
    error = state->error;
  }
  if (error) {
    std::rethrow_exception(error);
  }
  co_return index;
}

template <typename T>
struct TimeoutState {
  std::optional<T> value;
  std::exception_ptr error;
};

template <typename T>
Task<void> watch_timeout_task(Task<T> task, std::shared_ptr<TimeoutState<T>> state) {
  try {
    state->value.emplace(co_await std::move(task));
  } catch (...) {
    state->error = std::current_exception();
  }
}

struct TimeoutVoidState {
  std::exception_ptr error;
};

inline Task<void> watch_timeout_void(Task<void> task,
                                     std::shared_ptr<TimeoutVoidState> state) {
  try {
    co_await std::move(task);
  } catch (...) {
    state->error = std::current_exception();
  }
}

inline Task<void> timeout_sleep(Runtime& runtime, std::chrono::milliseconds timeout) {
  co_await sleep_for(runtime, timeout);
}

}  // namespace detail

// Waits until one of the tasks completes and returns its index. The other
// tasks keep running.
inline Task<std::size_t> when_any(Runtime& runtime, std::vector<Task<void>> tasks) {
  return detail::when_any_impl(runtime, std::move(tasks), false);
}

// Like when_any(), but requests cancellation on the losing tasks.
inline Task<std::size_t> race(Runtime& runtime, std::vector<Task<void>> tasks) {
  return detail::when_any_impl(runtime, std::move(tasks), true);
}

template <typename... Rest>
Task<std::size_t> when_any(Runtime& runtime, Task<void> first, Rest... rest) {
  std::vector<Task<void>> tasks;
  tasks.reserve(1 + sizeof...(rest));
  tasks.push_back(std::move(first));
  (tasks.push_back(std::move(rest)), ...);
  return when_any(runtime, std::move(tasks));
}

template <typename... Rest>
Task<std::size_t> race(Runtime& runtime, Task<void> first, Rest... rest) {
  std::vector<Task<void>> tasks;
  tasks.reserve(1 + sizeof...(rest));
  tasks.push_back(std::move(first));
  (tasks.push_back(std::move(rest)), ...);
  return race(runtime, std::move(tasks));
}

// Runs task with a deadline. Returns nullopt when the deadline wins; the task
// is cancelled in that case. Exceptions from a task that finished in time are
// rethrown.
template <typename T>
Task<std::optional<T>> with_timeout(Runtime& runtime, Task<T> task,
                                    std::chrono::milliseconds timeout) {
  auto state = std::make_shared<detail::TimeoutState<T>>();

  std::vector<Task<void>> tasks;
  tasks.reserve(2);
  tasks.push_back(detail::watch_timeout_task(std::move(task), state));
  tasks.push_back(detail::timeout_sleep(runtime, timeout));

  const std::size_t index = co_await race(runtime, std::move(tasks));
  if (index != 0) {
    co_return std::nullopt;
  }

  if (state->error) {
    std::rethrow_exception(state->error);
  }
  co_return std::move(state->value);
}

inline Task<bool> with_timeout(Runtime& runtime, Task<void> task,
                               std::chrono::milliseconds timeout) {
  auto state = std::make_shared<detail::TimeoutVoidState>();

  std::vector<Task<void>> tasks;
  tasks.reserve(2);
  tasks.push_back(detail::watch_timeout_void(std::move(task), state));
  tasks.push_back(detail::timeout_sleep(runtime, timeout));

  const std::size_t index = co_await race(runtime, std::move(tasks));
  if (index != 0) {
    co_return false;
  }

  if (state->error) {
    std::rethrow_exception(state->error);
  }
  co_return true;
}

}  // namespace cppkit::coro
