#pragma once

#include <cppkit/coro/FrameAllocator.h>

#include <coroutine>
#include <exception>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace cppkit::coro {

// Synchronous generator: values are produced lazily with co_yield and consumed
// with a range-for loop. Move-only value types are supported.
template <typename T>
class Generator {
 public:
  struct promise_type {
    std::optional<T> current;
    std::exception_ptr exception;

    static void* operator new(std::size_t size) { return detail::allocate_frame(size); }
    static void operator delete(void* pointer, std::size_t size) noexcept {
      detail::deallocate_frame(pointer, size);
    }
    static void operator delete(void* pointer) noexcept {
      detail::deallocate_frame(pointer, 0);
    }

    Generator get_return_object() noexcept {
      return Generator(std::coroutine_handle<promise_type>::from_promise(*this));
    }

    std::suspend_always initial_suspend() noexcept { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }

    template <typename U>
      requires std::constructible_from<T, U&&>
    std::suspend_always yield_value(U&& value) {
      current.emplace(std::forward<U>(value));
      return {};
    }

    void return_void() noexcept {}
    void unhandled_exception() noexcept { exception = std::current_exception(); }
  };

  using handle_type = std::coroutine_handle<promise_type>;

  class iterator {
   public:
    iterator() = default;

    T& operator*() const { return *owner_->handle_.promise().current; }
    T* operator->() const { return &operator*(); }

    iterator& operator++() {
      owner_->advance();
      if (owner_->done_) {
        owner_ = nullptr;
      }
      return *this;
    }

    void operator++(int) { (void)operator++(); }

    bool operator==(const iterator& other) const {
      return owner_ == other.owner_;
    }
    bool operator!=(const iterator& other) const { return !(*this == other); }

   private:
    friend class Generator;

    explicit iterator(Generator* owner) : owner_(owner) {}

    Generator* owner_ = nullptr;
  };

  Generator() noexcept = default;
  explicit Generator(handle_type handle) noexcept : handle_(handle) {}

  Generator(Generator&& other) noexcept
      : handle_(std::exchange(other.handle_, handle_type{})), done_(other.done_) {}

  Generator& operator=(Generator&& other) noexcept {
    if (this != &other) {
      if (handle_) {
        handle_.destroy();
      }
      handle_ = std::exchange(other.handle_, handle_type{});
      done_ = other.done_;
    }
    return *this;
  }

  Generator(const Generator&) = delete;
  Generator& operator=(const Generator&) = delete;

  ~Generator() {
    if (handle_) {
      handle_.destroy();
    }
  }

  iterator begin() {
    if (!handle_ || done_) {
      return iterator{};
    }
    handle_.resume();
    if (handle_.done()) {
      done_ = true;
      if (handle_.promise().exception) {
        std::rethrow_exception(handle_.promise().exception);
      }
      return iterator{};
    }
    return iterator(this);
  }

  iterator end() noexcept { return iterator{}; }

  bool valid() const noexcept { return static_cast<bool>(handle_); }

 private:
  void advance() {
    if (!handle_ || done_) {
      return;
    }
    handle_.resume();
    if (handle_.done()) {
      done_ = true;
      if (handle_.promise().exception) {
        std::rethrow_exception(handle_.promise().exception);
      }
    }
  }

  handle_type handle_{};
  bool done_ = false;
};

}  // namespace cppkit::coro
