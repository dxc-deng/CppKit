#pragma once

#include <cppkit/coro/FrameAllocator.h>

#include <concepts>
#include <coroutine>
#include <exception>
#include <optional>
#include <type_traits>
#include <utility>

namespace cppkit::coro {

// Asynchronous generator: the body may co_await before each co_yield.
//
//   AsyncGenerator<int> numbers(Runtime& runtime) {
//     for (int i = 0; i < 3; ++i) {
//       co_await sleep_for(runtime, 1ms);
//       co_yield i;
//     }
//   }
//
//   auto generator = numbers(runtime);
//   while (auto value = co_await generator.next()) {
//     use(*value);
//   }
//
// One consumer is supported at a time. next() must not be awaited while the
// generator is being destroyed.
template <typename T>
class AsyncGenerator {
 public:
  struct promise_type {
    std::optional<T> current;
    std::exception_ptr exception;
    std::coroutine_handle<> continuation;
    bool has_value = false;
    bool completed = false;

    static void* operator new(std::size_t size) { return detail::allocate_frame(size); }
    static void operator delete(void* pointer, std::size_t size) noexcept {
      detail::deallocate_frame(pointer, size);
    }
    static void operator delete(void* pointer) noexcept {
      detail::deallocate_frame(pointer, 0);
    }

    AsyncGenerator get_return_object() noexcept {
      return AsyncGenerator(std::coroutine_handle<promise_type>::from_promise(*this));
    }

    std::suspend_always initial_suspend() noexcept { return {}; }

    struct FinalAwaiter {
      bool await_ready() const noexcept { return false; }

      std::coroutine_handle<> await_suspend(
          std::coroutine_handle<promise_type> handle) noexcept {
        auto& promise = handle.promise();
        promise.completed = true;
        if (promise.continuation) {
          return std::exchange(promise.continuation, {});
        }
        return std::noop_coroutine();
      }

      void await_resume() noexcept {}
    };

    FinalAwaiter final_suspend() noexcept { return {}; }

    struct YieldAwaiter {
      bool await_ready() const noexcept { return false; }

      std::coroutine_handle<> await_suspend(
          std::coroutine_handle<promise_type> handle) noexcept {
        auto& promise = handle.promise();
        if (promise.continuation) {
          return std::exchange(promise.continuation, {});
        }
        return std::noop_coroutine();
      }

      void await_resume() noexcept {}
    };

    template <typename U>
      requires std::constructible_from<T, U&&>
    YieldAwaiter yield_value(U&& value) {
      current.emplace(std::forward<U>(value));
      has_value = true;
      return {};
    }

    void return_void() noexcept {}
    void unhandled_exception() noexcept { exception = std::current_exception(); }
  };

  using handle_type = std::coroutine_handle<promise_type>;

  class NextAwaiter {
   public:
    explicit NextAwaiter(handle_type handle) noexcept : handle_(handle) {}

    NextAwaiter(const NextAwaiter&) = delete;
    NextAwaiter& operator=(const NextAwaiter&) = delete;
    NextAwaiter(NextAwaiter&&) noexcept = default;
    NextAwaiter& operator=(NextAwaiter&&) noexcept = default;

    bool await_ready() const noexcept { return !handle_ || handle_.done(); }

    std::coroutine_handle<> await_suspend(std::coroutine_handle<> continuation) {
      auto& promise = handle_.promise();
      promise.continuation = continuation;
      return handle_;
    }

    std::optional<T> await_resume() {
      if (!handle_) {
        return std::nullopt;
      }

      auto& promise = handle_.promise();
      if (promise.exception) {
        std::exception_ptr exception = std::exchange(promise.exception, {});
        std::rethrow_exception(exception);
      }
      if (!promise.has_value) {
        return std::nullopt;
      }

      promise.has_value = false;
      std::optional<T> value(std::move(promise.current));
      promise.current.reset();
      return value;
    }

   private:
    handle_type handle_;
  };

  AsyncGenerator() noexcept = default;
  explicit AsyncGenerator(handle_type handle) noexcept : handle_(handle) {}

  AsyncGenerator(AsyncGenerator&& other) noexcept
      : handle_(std::exchange(other.handle_, handle_type{})) {}

  AsyncGenerator& operator=(AsyncGenerator&& other) noexcept {
    if (this != &other) {
      if (handle_) {
        handle_.destroy();
      }
      handle_ = std::exchange(other.handle_, handle_type{});
    }
    return *this;
  }

  AsyncGenerator(const AsyncGenerator&) = delete;
  AsyncGenerator& operator=(const AsyncGenerator&) = delete;

  ~AsyncGenerator() {
    if (handle_) {
      handle_.destroy();
    }
  }

  NextAwaiter next() noexcept { return NextAwaiter(handle_); }

  bool valid() const noexcept { return static_cast<bool>(handle_) && !handle_.done(); }

 private:
  handle_type handle_{};
};

}  // namespace cppkit::coro
