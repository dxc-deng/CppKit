#pragma once

#include <cppkit/container/RingBuffer.h>
#include <cppkit/log/OverflowPolicy.h>
#include <cppkit/log/Sink.h>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace cppkit::log {

// Forwards records to another sink on a dedicated thread. The queue is bounded;
// the overflow policy decides what happens when the consumer cannot keep up.
// flush() waits until every queued record has reached the target sink, and the
// destructor drains the queue before joining the worker.
class AsyncSink : public Sink {
 public:
  explicit AsyncSink(std::shared_ptr<Sink> target, std::size_t queue_capacity = 8192,
                     OverflowPolicy overflow = OverflowPolicy::k_block);
  ~AsyncSink() override;

  AsyncSink(const AsyncSink&) = delete;
  AsyncSink& operator=(const AsyncSink&) = delete;

  void log(const LogRecord& record) override;
  void flush() override;
  void set_pattern(std::string pattern) override;

  std::size_t queued_count() const;
  std::uint64_t dropped_count() const noexcept;
  const std::shared_ptr<Sink>& target() const noexcept { return target_; }

 private:
  void run();

  std::shared_ptr<Sink> target_;
  const std::size_t capacity_;
  const OverflowPolicy overflow_;

  mutable std::mutex mutex_;
  std::condition_variable work_available_;
  std::condition_variable space_available_;
  std::condition_variable idle_;
  container::RingBuffer<LogRecord> queue_;
  std::uint64_t flush_requested_ = 0;
  std::uint64_t flush_completed_ = 0;
  bool stopping_ = false;
  std::thread worker_;
  std::atomic<std::uint64_t> dropped_{0};
};

}  // namespace cppkit::log
