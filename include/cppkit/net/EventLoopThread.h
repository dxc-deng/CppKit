#pragma once

#include <cppkit/Error.h>
#include <cppkit/net/Callbacks.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace cppkit::net {

class EventLoop;

// Creates and runs an EventLoop on its own thread.
class EventLoopThread {
 public:
  EventLoopThread(const EventLoopThread&) = delete;
  EventLoopThread& operator=(const EventLoopThread&) = delete;
  EventLoopThread(EventLoopThread&&) = delete;
  EventLoopThread& operator=(EventLoopThread&&) = delete;

 public:
  explicit EventLoopThread(ThreadInitCallback callback = {}, std::string name = "EventLoopThread");
  ~EventLoopThread();

  // Starts the worker thread and returns the loop owned by it. The pointer is
  // valid only while the loop is running; use stop() to shut it down. Failure
  // to start is reported as errc::k_shutdown.
  Result<EventLoop*> start_loop();

  // Stops the loop and joins the worker thread. Idempotent.
  void stop();

 private:
  void thread_func();

  EventLoop* loop_ = nullptr;
  bool started_ = false;
  bool exiting_ = false;
  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable condition_;
  ThreadInitCallback callback_;
  std::string name_;
};

}  // namespace cppkit::net