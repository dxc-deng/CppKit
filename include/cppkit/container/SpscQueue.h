#pragma once

#include <atomic>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace cppkit::container {

// Bounded lock-free queue for exactly one producer thread and one consumer
// thread. Capacity is rounded up to a power of two.
template <class T>
class SpscQueue {
 public:
  using size_type = std::size_t;

  explicit SpscQueue(size_type capacity)
      : capacity_(std::bit_ceil(capacity < 2 ? size_type{2} : capacity)),
        mask_(capacity_ - 1) {
    data_ = allocator_.allocate(capacity_);
  }

  SpscQueue(const SpscQueue&) = delete;
  SpscQueue& operator=(const SpscQueue&) = delete;

  ~SpscQueue() {
    const std::uint64_t tail = tail_.load(std::memory_order_relaxed);
    const std::uint64_t head = head_.load(std::memory_order_relaxed);
    for (std::uint64_t index = tail; index != head; ++index) {
      std::destroy_at(data_ + (index & mask_));
    }
    allocator_.deallocate(data_, capacity_);
  }

  bool try_push(const T& value) { return try_emplace(value); }
  bool try_push(T&& value) { return try_emplace(std::move(value)); }

  template <class... Args>
  bool try_emplace(Args&&... args) {
    const std::uint64_t head = head_.load(std::memory_order_relaxed);
    const std::uint64_t tail = tail_.load(std::memory_order_acquire);
    if (head - tail >= capacity_) {
      return false;
    }
    std::construct_at(data_ + (head & mask_), std::forward<Args>(args)...);
    head_.store(head + 1, std::memory_order_release);
    return true;
  }

  bool try_pop(T& value) {
    const std::uint64_t tail = tail_.load(std::memory_order_relaxed);
    const std::uint64_t head = head_.load(std::memory_order_acquire);
    if (tail == head) {
      return false;
    }
    T* slot = data_ + (tail & mask_);
    value = std::move(*slot);
    std::destroy_at(slot);
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }

  size_type size_approx() const noexcept {
    const std::uint64_t head = head_.load(std::memory_order_acquire);
    const std::uint64_t tail = tail_.load(std::memory_order_acquire);
    return static_cast<size_type>(head - tail);
  }

  bool empty() const noexcept {
    return head_.load(std::memory_order_acquire) ==
           tail_.load(std::memory_order_acquire);
  }

  size_type capacity() const noexcept { return capacity_; }

 private:
  std::allocator<T> allocator_;
  T* data_ = nullptr;
  const size_type capacity_;
  const size_type mask_;

  alignas(64) std::atomic<std::uint64_t> head_{0};
  alignas(64) std::atomic<std::uint64_t> tail_{0};
};

}  // namespace cppkit::container
