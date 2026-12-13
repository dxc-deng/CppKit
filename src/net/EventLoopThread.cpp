#include <cppkit/net/EventLoopThread.h>

#include <cppkit/net/EventLoop.h>

#include "../common/PlatformUtil.h"

#include <string>
#include <utility>

namespace cppkit::net {

EventLoopThread::EventLoopThread(ThreadInitCallback callback, std::string name)
    : callback_(std::move(callback)), name_(std::move(name)) {}

EventLoopThread::~EventLoopThread() { stop(); }

void EventLoopThread::stop() {
  {
    // Holding the mutex guarantees that thread_func() cannot clear loop_ and
    // destroy the EventLoop before quit() finishes using it.
    std::lock_guard<std::mutex> lock(mutex_);
    exiting_ = true;
    if (loop_ != nullptr) {
      loop_->quit();
    }
  }
  if (thread_.joinable()) {
    thread_.join();
  }
}

EventLoop* EventLoopThread::start_loop() {
  auto result = try_start_loop();
  return result ? *result : nullptr;
}

Result<EventLoop*> EventLoopThread::try_start_loop() {
  std::unique_lock<std::mutex> lock(mutex_);
  if (exiting_) {
    return cppkit::fail(cppkit::errc::k_shutdown, name_);
  }
  if (!started_) {
    started_ = true;
    try {
      thread_ = std::thread([this] { thread_func(); });
    } catch (...) {
      started_ = false;
      return std::unexpected(cppkit::from_exception(std::current_exception()));
    }
  }

  condition_.wait(lock, [this] { return loop_ != nullptr || exiting_; });
  if (loop_ == nullptr) {
    return cppkit::fail(cppkit::errc::k_shutdown, name_);
  }
  return loop_;
}

void EventLoopThread::thread_func() {
  detail::set_current_thread_name(name_);

  EventLoop loop;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    loop_ = &loop;
    condition_.notify_all();
  }

  if (callback_) {
    callback_(&loop);
  }

  loop.loop();

  {
    std::lock_guard<std::mutex> lock(mutex_);
    loop_ = nullptr;
  }
}

}  // namespace cppkit::net