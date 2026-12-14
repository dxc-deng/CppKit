#pragma once

#include <cppkit/Error.h>
#include <cppkit/coro/Cancel.h>
#include <cppkit/coro/FrameAllocator.h>
#include <cppkit/coro/Runtime.h>

#include <chrono>
#include <coroutine>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <type_traits>
#include <utility>

namespace cppkit::coro {

namespace detail {

// Called when a detached coroutine exits with an uncaught exception.
void log_unhandled_exception(std::exception_ptr exception) noexcept;

// Resumes the continuation on completion. If the task was detached, the
// coroutine frame is finalized and destroyed automatically.
struct FinalAwaiter {
  bool detached;

  bool await_ready() const noexcept { return detached; }

  template <typename Promise>
  std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> handle) noexcept {
    set_current_cancellation_token(handle.promise().parent_token);
    const std::coroutine_handle<> continuation = handle.promise().continuation;
    return continuation ? continuation : std::noop_coroutine();
  }

  void await_resume() noexcept {}
};

struct PromiseBase {
  static void* operator new(std::size_t size) { return detail::allocate_frame(size); }
  static void operator delete(void* pointer, std::size_t size) noexcept {
    detail::deallocate_frame(pointer, size);
  }
  static void operator delete(void* pointer) noexcept {
    detail::deallocate_frame(pointer, 0);
  }

  std::coroutine_handle<> continuation{};
  bool detached = false;
  std::exception_ptr exception;
  std::shared_ptr<std::stop_source> stop_source = std::make_shared<std::stop_source>();
  std::stop_token parent_token;
  std::optional<std::stop_callback<std::function<void()>>> parent_cancel;

  std::suspend_always initial_suspend() noexcept { return {}; }

  FinalAwaiter final_suspend() noexcept {
    if (detached && exception) {
      try {
        std::rethrow_exception(exception);
      } catch (const TaskCancelled&) {
        // Cancellation is not an application error.
      } catch (...) {
        log_unhandled_exception(exception);
      }
    }
    return FinalAwaiter{detached};
  }

  void unhandled_exception() noexcept { exception = std::current_exception(); }
};

}  // namespace detail

template <typename T>
class Task;

template <typename T>
class TaskHandle;

template <typename T>
TaskHandle<T> spawn(Runtime& runtime, Task<T> task);

// Lazy coroutine task. It starts only when co_awaited or passed to spawn().
// Tasks are movability-only and must be driven by a Runtime.
template <typename T>
class Task {
 public:
  static_assert(!std::is_reference_v<T>, "Task<T&> is not supported");

  struct promise_type : detail::PromiseBase {
    std::optional<T> value;

    Task get_return_object() noexcept {
      return Task(std::coroutine_handle<promise_type>::from_promise(*this));
    }

    template <typename U>
    void return_value(U&& result) {
      value.emplace(std::forward<U>(result));
    }

    T result() {
      if (exception) {
        std::rethrow_exception(exception);
      }
      if (!value) {
        throw std::runtime_error("Task completed without a value");
      }
      return std::move(*value);
    }
  };

  using Handle = std::coroutine_handle<promise_type>;

  Task() noexcept = default;
  explicit Task(Handle handle) noexcept : handle_(handle) {}

  Task(Task&& other) noexcept : handle_(std::exchange(other.handle_, Handle{})) {}

  Task& operator=(Task&& other) noexcept {
    if (this != &other) {
      if (handle_) {
        handle_.destroy();
      }
      handle_ = std::exchange(other.handle_, Handle{});
    }
    return *this;
  }

  Task(const Task&) = delete;
  Task& operator=(const Task&) = delete;

  ~Task() {
    if (handle_) {
      handle_.destroy();
    }
  }

  bool valid() const noexcept { return static_cast<bool>(handle_); }

  std::shared_ptr<std::stop_source> stop_source() const noexcept {
    return handle_ ? handle_.promise().stop_source : nullptr;
  }

  std::stop_token stop_token() const noexcept {
    const auto source = stop_source();
    return source ? source->get_token() : std::stop_token{};
  }

  void cancel() noexcept {
    if (const auto source = stop_source()) {
      (void)source->request_stop();
    }
  }

  class Awaiter {
   public:
    explicit Awaiter(Handle handle, bool owns = false) noexcept
        : handle_(handle), owns_(owns) {}

    Awaiter(const Awaiter&) = delete;
    Awaiter& operator=(const Awaiter&) = delete;

    ~Awaiter() {
      if (owns_ && handle_) {
        handle_.destroy();
      }
    }

    bool await_ready() const noexcept { return !handle_; }

    std::coroutine_handle<> await_suspend(std::coroutine_handle<> continuation) noexcept {
      auto& promise = handle_.promise();
      promise.continuation = continuation;
      promise.parent_token = current_cancellation_token();
      try {
        if (promise.parent_token.stop_possible()) {
          promise.parent_cancel.emplace(
              promise.parent_token,
              [source = promise.stop_source] { (void)source->request_stop(); });
        }
      } catch (...) {
        // Cancellation propagation is best-effort if the callback cannot be
        // allocated; the task still runs normally.
      }
      set_current_cancellation_token(promise.stop_source->get_token());
      return handle_;
    }

    T await_resume() {
      if (!handle_) {
        throw std::runtime_error("co_await on an empty Task");
      }
      return handle_.promise().result();
    }

   private:
    Handle handle_;
    bool owns_ = false;
  };

  Awaiter operator co_await() && noexcept { return Awaiter(handle_); }

  // Consumes the task. Provided so `co_await task` works on an lvalue; the
  // task becomes empty and must not be awaited again.
  Awaiter operator co_await() & noexcept { return Awaiter(std::exchange(handle_, Handle{}), true); }

 private:
  template <typename U>
  friend TaskHandle<U> spawn(Runtime& runtime, Task<U> task);

  bool start(Runtime& runtime) {
    if (!handle_) {
      return false;
    }

    Handle handle = std::exchange(handle_, Handle{});
    handle.promise().detached = true;

    struct HandleGuard {
      Handle handle;
      bool resumed = false;

      ~HandleGuard() {
        if (!resumed && handle) {
          handle.destroy();
        }
      }
    };

    auto guard = std::make_shared<HandleGuard>();
    guard->handle = handle;
    const std::stop_token token = handle.promise().stop_source->get_token();
    return runtime.post([guard, token] {
      if (guard->resumed) {
        return;
      }
      guard->resumed = true;
      ScopedCancellationToken scoped(token);
      guard->handle.resume();
    });
  }

  Handle handle_{};
};

template <>
class Task<void> {
 public:
  struct promise_type : detail::PromiseBase {
    Task get_return_object() noexcept {
      return Task(std::coroutine_handle<promise_type>::from_promise(*this));
    }

    void return_void() noexcept {}

    void check() {
      if (exception) {
        std::rethrow_exception(exception);
      }
    }
  };

  using Handle = std::coroutine_handle<promise_type>;

  Task() noexcept = default;
  explicit Task(Handle handle) noexcept : handle_(handle) {}

  Task(Task&& other) noexcept : handle_(std::exchange(other.handle_, Handle{})) {}

  Task& operator=(Task&& other) noexcept {
    if (this != &other) {
      if (handle_) {
        handle_.destroy();
      }
      handle_ = std::exchange(other.handle_, Handle{});
    }
    return *this;
  }

  Task(const Task&) = delete;
  Task& operator=(const Task&) = delete;

  ~Task() {
    if (handle_) {
      handle_.destroy();
    }
  }

  bool valid() const noexcept { return static_cast<bool>(handle_); }

  std::shared_ptr<std::stop_source> stop_source() const noexcept {
    return handle_ ? handle_.promise().stop_source : nullptr;
  }

  std::stop_token stop_token() const noexcept {
    const auto source = stop_source();
    return source ? source->get_token() : std::stop_token{};
  }

  void cancel() noexcept {
    if (const auto source = stop_source()) {
      (void)source->request_stop();
    }
  }

  class Awaiter {
   public:
    explicit Awaiter(Handle handle, bool owns = false) noexcept
        : handle_(handle), owns_(owns) {}

    Awaiter(const Awaiter&) = delete;
    Awaiter& operator=(const Awaiter&) = delete;

    ~Awaiter() {
      if (owns_ && handle_) {
        handle_.destroy();
      }
    }

    bool await_ready() const noexcept { return !handle_; }

    std::coroutine_handle<> await_suspend(std::coroutine_handle<> continuation) noexcept {
      auto& promise = handle_.promise();
      promise.continuation = continuation;
      promise.parent_token = current_cancellation_token();
      try {
        if (promise.parent_token.stop_possible()) {
          promise.parent_cancel.emplace(
              promise.parent_token,
              [source = promise.stop_source] { (void)source->request_stop(); });
        }
      } catch (...) {
      }
      set_current_cancellation_token(promise.stop_source->get_token());
      return handle_;
    }

    void await_resume() {
      if (!handle_) {
        throw std::runtime_error("co_await on an empty Task");
      }
      handle_.promise().check();
    }

   private:
    Handle handle_;
    bool owns_ = false;
  };

  Awaiter operator co_await() && noexcept { return Awaiter(handle_); }

  // Consumes the task; see the primary template overload.
  Awaiter operator co_await() & noexcept { return Awaiter(std::exchange(handle_, Handle{}), true); }

 private:
  template <typename U>
  friend TaskHandle<U> spawn(Runtime& runtime, Task<U> task);

  bool start(Runtime& runtime) {
    if (!handle_) {
      return false;
    }

    Handle handle = std::exchange(handle_, Handle{});
    handle.promise().detached = true;

    struct HandleGuard {
      Handle handle;
      bool resumed = false;

      ~HandleGuard() {
        if (!resumed && handle) {
          handle.destroy();
        }
      }
    };

    auto guard = std::make_shared<HandleGuard>();
    guard->handle = handle;
    const std::stop_token token = handle.promise().stop_source->get_token();
    return runtime.post([guard, token] {
      if (guard->resumed) {
        return;
      }
      guard->resumed = true;
      ScopedCancellationToken scoped(token);
      guard->handle.resume();
    });
  }

  Handle handle_{};
};

namespace detail {

struct TaskCompletion {
  mutable std::mutex mutex;
  std::coroutine_handle<> waiter;
  Runtime* runtime = nullptr;
  bool done = false;

  bool is_done() const {
    std::lock_guard<std::mutex> lock(mutex);
    return done;
  }

  // Stores a converted failure before the future is made ready. join_result()
  // reads this instead of touching the exception object, which may be released
  // concurrently by the watcher coroutine.
  void set_failure(Error error) {
    std::lock_guard<std::mutex> lock(mutex);
    failure_ = std::move(error);
  }

  std::optional<Error> failure() const {
    std::lock_guard<std::mutex> lock(mutex);
    return failure_;
  }

  void notify() {
    std::coroutine_handle<> handle;
    {
      std::lock_guard<std::mutex> lock(mutex);
      done = true;
      handle = std::exchange(waiter, {});
    }
    if (handle && runtime != nullptr) {
      (void)runtime->post([handle] { handle.resume(); });
    }
  }

 private:
  std::optional<Error> failure_;
};

}  // namespace detail

// Handle for a launched Task. It supports cancellation, blocking join(), and
// asynchronous co_await (the result is delivered by the runtime).
template <typename T>
class TaskHandle {
 public:
  TaskHandle() = default;

  TaskHandle(std::future<T> future, std::shared_ptr<std::stop_source> stop_source,
             Runtime* runtime, std::shared_ptr<detail::TaskCompletion> completion)
      : future_(std::move(future)),
        stop_source_(std::move(stop_source)),
        runtime_(runtime),
        completion_(std::move(completion)) {}

  TaskHandle(TaskHandle&&) noexcept = default;
  TaskHandle& operator=(TaskHandle&&) noexcept = default;

  TaskHandle(const TaskHandle&) = delete;
  TaskHandle& operator=(const TaskHandle&) = delete;

  void cancel() noexcept {
    if (stop_source_) {
      (void)stop_source_->request_stop();
    }
  }

  bool done() const {
    return future_.valid() &&
           future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
  }

  T join() {
    if (!future_.valid()) {
      throw std::logic_error("TaskHandle::join() on an empty handle");
    }
    if (runtime_ != nullptr && runtime_->is_in_runtime_thread()) {
      throw std::logic_error("TaskHandle::join() must not run on the runtime thread");
    }
    return future_.get();
  }

  Result<T> join_result() noexcept {
    if (!future_.valid()) {
      return cppkit::fail(cppkit::errc::k_invalid_state,
                          "TaskHandle::join_result() on an empty handle");
    }
    if (runtime_ != nullptr && runtime_->is_in_runtime_thread()) {
      return cppkit::fail(cppkit::errc::k_invalid_state,
                          "TaskHandle::join_result() must not run on the runtime thread");
    }

    try {
      if constexpr (std::is_void_v<T>) {
        future_.get();
        return cppkit::ok();
      } else {
        return future_.get();
      }
    } catch (...) {
      if (completion_ != nullptr) {
        if (auto failure = completion_->failure()) {
          return std::unexpected(std::move(*failure));
        }
      }
      return cppkit::fail(cppkit::errc::k_unknown, "unknown exception");
    }
  }

  std::future<T>& future() noexcept { return future_; }

  class Awaiter {
   public:
    explicit Awaiter(TaskHandle* handle) noexcept : handle_(handle) {}

    bool await_ready() {
      return handle_ == nullptr || handle_->completion_ == nullptr ||
             handle_->completion_->is_done();
    }

    bool await_suspend(std::coroutine_handle<> continuation) {
      if (handle_ == nullptr || handle_->completion_ == nullptr) {
        return false;
      }
      std::lock_guard<std::mutex> lock(handle_->completion_->mutex);
      if (handle_->completion_->done) {
        return false;
      }
      handle_->completion_->waiter = continuation;
      return true;
    }

    T await_resume() {
      if (handle_ == nullptr || !handle_->future_.valid()) {
        throw std::logic_error("co_await on an empty TaskHandle");
      }
      return handle_->future_.get();
    }

   private:
    TaskHandle* handle_;
  };

  Awaiter operator co_await() && noexcept { return Awaiter(this); }
  Awaiter operator co_await() & noexcept { return Awaiter(this); }

 private:
  std::future<T> future_;
  std::shared_ptr<std::stop_source> stop_source_;
  Runtime* runtime_ = nullptr;
  std::shared_ptr<detail::TaskCompletion> completion_;
};

namespace detail {

// Converts an exception on the watcher thread, before it is published to the
// future. join_result() then reads this Error instead of the exception object.
inline Error classify_task_exception(std::exception_ptr exception) noexcept {
  try {
    std::rethrow_exception(exception);
  } catch (const TaskCancelled& error) {
    return Error(make_error_code(errc::k_cancelled), error.what());
  } catch (const std::system_error& error) {
    return Error(error.code(), error.what());
  } catch (const std::exception& error) {
    return Error(make_error_code(errc::k_unknown), error.what());
  } catch (...) {
    return Error(make_error_code(errc::k_unknown), "unknown exception");
  }
}

template <typename T>
Task<void> watch_task(Task<T> task, std::promise<T> promise,
                      std::shared_ptr<TaskCompletion> completion) {
  std::exception_ptr exception;
  try {
    if constexpr (std::is_void_v<T>) {
      co_await std::move(task);
      promise.set_value();
    } else {
      promise.set_value(co_await std::move(task));
    }
  } catch (...) {
    exception = std::current_exception();
  }

  if (exception) {
    completion->set_failure(classify_task_exception(exception));

    // Destroy the child frame before publishing the exception. The frame owns
    // an exception_ptr to the same object, so releasing it concurrently with
    // the future machinery would be a race.
    task = Task<T>{};

    try {
      std::rethrow_exception(exception);
    } catch (const TaskCancelled&) {
      // Cancellation is expected and is delivered through the handle.
    } catch (...) {
      log_unhandled_exception(exception);
    }
    promise.set_exception(exception);
  }

  completion->notify();
}

}  // namespace detail

template <typename T>
TaskHandle<T> spawn(Runtime& runtime, Task<T> task) {
  auto source = task.stop_source();
  std::promise<T> promise;
  auto future = promise.get_future();
  auto completion = std::make_shared<detail::TaskCompletion>();
  completion->runtime = &runtime;

  auto watcher = detail::watch_task(std::move(task), std::move(promise), completion);
  (void)watcher.start(runtime);

  return TaskHandle<T>(std::move(future), std::move(source), &runtime, std::move(completion));
}

template <typename T>
TaskHandle<T> spawn(Runtime* runtime, Task<T> task) {
  if (runtime == nullptr) {
    throw std::invalid_argument("spawn: Runtime is null");
  }
  return spawn(*runtime, std::move(task));
}

// Runs a Task to completion on the given Runtime and blocks until it returns.
// This must not be called from the runtime's own threads.
template <typename T>
T sync_wait(Runtime& runtime, Task<T> task) {
  return spawn(runtime, std::move(task)).join();
}

}  // namespace cppkit::coro
