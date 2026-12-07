#pragma once

#include <cppkit/net/Callbacks.h>

#include <memory>
#include <string>
#include <vector>

namespace cppkit::net {

class EventLoop;
class EventLoopThread;

// A pool of EventLoopThreads used for I/O. get_next_loop() round-robins over the
// pool; with zero threads it returns the base loop.
class EventLoopThreadPool {
 public:
  EventLoopThreadPool(const EventLoopThreadPool&) = delete;
  EventLoopThreadPool& operator=(const EventLoopThreadPool&) = delete;
  EventLoopThreadPool(EventLoopThreadPool&&) = delete;
  EventLoopThreadPool& operator=(EventLoopThreadPool&&) = delete;

 public:
  EventLoopThreadPool(EventLoop* base_loop, std::string name = "EventLoopThreadPool");
  ~EventLoopThreadPool();

  void set_thread_num(int num_threads);
  void start(ThreadInitCallback callback = {});

  // Stops all loops and joins the worker threads. Idempotent.
  void stop();

  EventLoop* get_next_loop();
  std::vector<EventLoop*> get_all_loops() const;

  bool started() const noexcept { return started_; }

 private:
  EventLoop* base_loop_;
  std::string name_;
  bool started_ = false;
  int num_threads_ = 0;
  size_t next_loop_ = 0;
  std::vector<std::unique_ptr<EventLoopThread>> threads_;
  std::vector<EventLoop*> loops_;
};

}  // namespace cppkit::net