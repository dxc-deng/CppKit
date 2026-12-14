#pragma once

#include <cppkit/Error.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace cppkit::container {

// Fixed-capacity FIFO ring buffer. Storage is allocated once; push/pop never
// allocate. Not thread-safe; use an external lock or SpscQueue when needed.
template <class T>
class RingBuffer {
 public:
  using value_type = T;
  using size_type = std::size_t;

  explicit RingBuffer(size_type capacity) : capacity_(capacity) {
    if (capacity_ == 0) {
      throw std::invalid_argument("RingBuffer capacity must be greater than zero");
    }
    data_ = allocator_.allocate(capacity_);
  }

  RingBuffer(const RingBuffer&) = delete;
  RingBuffer& operator=(const RingBuffer&) = delete;

  RingBuffer(RingBuffer&& other) noexcept
      : allocator_(std::move(other.allocator_)),
        data_(std::exchange(other.data_, nullptr)),
        capacity_(std::exchange(other.capacity_, 0)),
        head_(std::exchange(other.head_, 0)),
        size_(std::exchange(other.size_, 0)) {}

  RingBuffer& operator=(RingBuffer&& other) noexcept {
    if (this != &other) {
      clear();
      if (data_ != nullptr) {
        allocator_.deallocate(data_, capacity_);
      }
      data_ = std::exchange(other.data_, nullptr);
      capacity_ = std::exchange(other.capacity_, 0);
      head_ = std::exchange(other.head_, 0);
      size_ = std::exchange(other.size_, 0);
    }
    return *this;
  }

  ~RingBuffer() {
    clear();
    if (data_ != nullptr) {
      allocator_.deallocate(data_, capacity_);
    }
  }

  Status try_push(const T& value) { return try_emplace(value); }
  Status try_push(T&& value) { return try_emplace(std::move(value)); }

  template <class... Args>
  Status try_emplace(Args&&... args) {
    if (full()) {
      return cppkit::fail(cppkit::errc::k_overflow, "ring buffer is full");
    }
    const size_type index = (head_ + size_) % capacity_;
    std::construct_at(data_ + index, std::forward<Args>(args)...);
    ++size_;
    return cppkit::ok();
  }

  // Pushes and evicts the oldest element when full. Returns true when an
  // element was overwritten.
  bool push_overwrite(const T& value) { return push_overwrite_impl(value); }
  bool push_overwrite(T&& value) {
    return push_overwrite_impl(std::move(value));
  }

  std::optional<T> try_pop() {
    if (empty()) {
      return std::nullopt;
    }
    std::optional<T> value(std::move(data_[head_]));
    std::destroy_at(data_ + head_);
    head_ = (head_ + 1) % capacity_;
    --size_;
    return value;
  }

  T& front() {
    assert(!empty());
    return data_[head_];
  }
  const T& front() const {
    assert(!empty());
    return data_[head_];
  }

  T& back() {
    assert(!empty());
    return data_[(head_ + size_ - 1) % capacity_];
  }
  const T& back() const {
    assert(!empty());
    return data_[(head_ + size_ - 1) % capacity_];
  }

  T& operator[](size_type index) {
    assert(index < size_);
    return data_[(head_ + index) % capacity_];
  }
  const T& operator[](size_type index) const {
    assert(index < size_);
    return data_[(head_ + index) % capacity_];
  }

  // Contiguous readable region starting at front(). A second call after
  // consuming this span can expose the wrapped remainder.
  std::span<const T> contiguous_front() const noexcept {
    if (size_ == 0) {
      return {};
    }
    const size_type length = std::min(size_, capacity_ - head_);
    return std::span<const T>(data_ + head_, length);
  }

  void clear() noexcept {
    for (size_type i = 0; i < size_; ++i) {
      std::destroy_at(data_ + (head_ + i) % capacity_);
    }
    head_ = 0;
    size_ = 0;
  }

  size_type size() const noexcept { return size_; }
  size_type capacity() const noexcept { return capacity_; }
  bool empty() const noexcept { return size_ == 0; }
  bool full() const noexcept { return size_ == capacity_; }

 private:
  template <class U>
  bool push_overwrite_impl(U&& value) {
    bool overwritten = false;
    if (full()) {
      std::destroy_at(data_ + head_);
      head_ = (head_ + 1) % capacity_;
      --size_;
      overwritten = true;
    }
    const size_type index = (head_ + size_) % capacity_;
    std::construct_at(data_ + index, std::forward<U>(value));
    ++size_;
    return overwritten;
  }

  std::allocator<T> allocator_;
  T* data_ = nullptr;
  size_type capacity_ = 0;
  size_type head_ = 0;
  size_type size_ = 0;
};

}  // namespace cppkit::container
