#include <cppkit/log/AsyncSink.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace cppkit::log {

AsyncSink::AsyncSink(std::shared_ptr<Sink> target, std::size_t queue_capacity,
                     OverflowPolicy overflow)
    : target_(std::move(target)),
      capacity_(queue_capacity == 0 ? 1 : queue_capacity),
      overflow_(overflow) {
  if (!target_) {
    throw std::invalid_argument("AsyncSink requires a non-null target sink");
  }
  worker_ = std::thread([this] { run(); });
}

AsyncSink::~AsyncSink() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  work_available_.notify_all();
  space_available_.notify_all();
  idle_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
}

void AsyncSink::log(const LogRecord& record) {
  if (!should_log(record.level)) {
    return;
  }

  std::unique_lock<std::mutex> lock(mutex_);
  if (stopping_) {
    dropped_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  if (queue_.size() >= capacity_) {
    switch (overflow_) {
      case OverflowPolicy::k_block:
        space_available_.wait(lock, [this] {
          return queue_.size() < capacity_ || stopping_;
        });
        if (stopping_) {
          dropped_.fetch_add(1, std::memory_order_relaxed);
          return;
        }
        break;
      case OverflowPolicy::k_discard_newest:
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return;
      case OverflowPolicy::k_discard_oldest:
        queue_.pop_front();
        dropped_.fetch_add(1, std::memory_order_relaxed);
        break;
    }
  }

  queue_.push_back(record);
  work_available_.notify_one();
}

void AsyncSink::flush() {
  std::unique_lock<std::mutex> lock(mutex_);
  if (stopping_) {
    return;
  }

  const std::uint64_t requested = ++flush_requested_;
  work_available_.notify_one();
  idle_.wait(lock, [this, requested] {
    return flush_completed_ >= requested || stopping_;
  });
}

void AsyncSink::set_pattern(std::string pattern) {
  target_->set_pattern(std::move(pattern));
}

std::size_t AsyncSink::queued_count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return queue_.size();
}

std::uint64_t AsyncSink::dropped_count() const noexcept {
  return dropped_.load(std::memory_order_relaxed);
}

void AsyncSink::run() {
  std::unique_lock<std::mutex> lock(mutex_);
  for (;;) {
    work_available_.wait(lock, [this] {
      return !queue_.empty() || stopping_ || flush_requested_ > flush_completed_;
    });

    if (!queue_.empty()) {
      LogRecord record = std::move(queue_.front());
      queue_.pop_front();
      lock.unlock();
      space_available_.notify_one();
      try {
        target_->log(record);
      } catch (...) {
      }
      lock.lock();
      continue;
    }

    if (flush_requested_ > flush_completed_) {
      const std::uint64_t requested = flush_requested_;
      lock.unlock();
      try {
        target_->flush();
      } catch (...) {
      }
      lock.lock();
      flush_completed_ = requested;
      idle_.notify_all();
      continue;
    }

    break;
  }

  lock.unlock();
  try {
    target_->flush();
  } catch (...) {
  }
}

}  // namespace cppkit::log
