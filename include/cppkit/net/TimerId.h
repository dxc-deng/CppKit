#pragma once

#include <cstdint>

namespace cppkit::net {

class EventLoop;

// Opaque handle to a timer. cancel() is thread-safe. Using a TimerId after its
// EventLoop has been destroyed is undefined behavior.
class TimerId {
 public:
  TimerId() = default;
  TimerId(EventLoop* loop, uint64_t id) noexcept : loop_(loop), id_(id) {}

  void cancel() const;

  bool valid() const noexcept { return loop_ != nullptr && id_ != 0; }
  EventLoop* loop() const noexcept { return loop_; }
  uint64_t id() const noexcept { return id_; }

 private:
  EventLoop* loop_ = nullptr;
  uint64_t id_ = 0;
};

}  // namespace cppkit::net