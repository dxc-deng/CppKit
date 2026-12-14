#pragma once

#include <cppkit/Error.h>

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace cppkit::container {

// Bounded blocking multi-producer/multi-consumer queue. close() wakes every
// waiter; pushes fail with k_shutdown and pops return nullopt once drained.
template <class T>
class MpmcQueue {
 public:
  using size_type = std::size_t;

  explicit MpmcQueue(size_type capacity) : capacity_(capacity) {
    if (capacity_ == 0) {
      throw std::invalid_argument("MpmcQueue capacity must be greater than zero");
    }
  }

  MpmcQueue(const MpmcQueue&) = delete;
  MpmcQueue& operator=(const MpmcQueue&) = delete;

  Status try_push(const T& value) { return try_emplace(value); }
  Status try_push(T&& value) { return try_emplace(std::move(value)); }

  template <class... Args>
  Status try_emplace(Args&&... args) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closed_) {
      return cppkit::fail(cppkit::errc::k_shutdown, "queue is closed");
    }
    if (queue_.size() >= capacity_) {
      return cppkit::fail(cppkit::errc::k_overflow, "queue is full");
    }
    queue_.emplace_back(std::forward<Args>(args)...);
    not_empty_.notify_one();
    return cppkit::ok();
  }

  template <class... Args>
  Status push(Args&&... args) {
    std::unique_lock<std::mutex> lock(mutex_);
    not_full_.wait(lock, [this] { return closed_ || queue_.size() < capacity_; });
    if (closed_) {
      return cppkit::fail(cppkit::errc::k_shutdown, "queue is closed");
    }
    queue_.emplace_back(std::forward<Args>(args)...);
    not_empty_.notify_one();
    return cppkit::ok();
  }

  std::optional<T> try_pop() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (queue_.empty()) {
      return std::nullopt;
    }
    std::optional<T> value(std::move(queue_.front()));
    queue_.pop_front();
    not_full_.notify_one();
    return value;
  }

  std::optional<T> pop() {
    std::unique_lock<std::mutex> lock(mutex_);
    not_empty_.wait(lock, [this] { return closed_ || !queue_.empty(); });
    if (queue_.empty()) {
      return std::nullopt;
    }
    std::optional<T> value(std::move(queue_.front()));
    queue_.pop_front();
    not_full_.notify_one();
    return value;
  }

  void close() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (closed_) {
        return;
      }
      closed_ = true;
    }
    not_empty_.notify_all();
    not_full_.notify_all();
  }

  size_type size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
  }

  size_type capacity() const noexcept { return capacity_; }

  bool empty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.empty();
  }

  bool closed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return closed_;
  }

 private:
  const size_type capacity_;
  mutable std::mutex mutex_;
  std::condition_variable not_empty_;
  std::condition_variable not_full_;
  std::deque<T> queue_;
  bool closed_ = false;
};

}  // namespace cppkit::container
