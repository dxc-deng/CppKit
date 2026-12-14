#include <cppkit/net/EventLoopThreadPool.h>

#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>

#include <cassert>

namespace cppkit::net {

EventLoopThreadPool::EventLoopThreadPool(EventLoop* base_loop, std::string name)
    : base_loop_(base_loop), name_(std::move(name)) {}

EventLoopThreadPool::~EventLoopThreadPool() { stop(); }

void EventLoopThreadPool::stop() {
  for (auto& thread : threads_) {
    thread->stop();
  }
  threads_.clear();
  loops_.clear();
  started_ = false;
}

void EventLoopThreadPool::set_thread_num(int num_threads) {
  assert(!started_);
  assert(num_threads >= 0);
  num_threads_ = num_threads;
}

void EventLoopThreadPool::start(ThreadInitCallback callback) {
  assert(!started_);
  started_ = true;

  threads_.reserve(static_cast<size_t>(num_threads_));
  loops_.reserve(static_cast<size_t>(num_threads_));

  for (int i = 0; i < num_threads_; ++i) {
    auto thread = std::make_unique<EventLoopThread>(callback, name_ + std::to_string(i));
    loops_.push_back(thread->start_loop().value());
    threads_.push_back(std::move(thread));
  }
}

EventLoop* EventLoopThreadPool::get_next_loop() {
  if (loops_.empty()) {
    return base_loop_;
  }
  EventLoop* loop = loops_[next_loop_];
  next_loop_ = (next_loop_ + 1) % loops_.size();
  return loop;
}

std::vector<EventLoop*> EventLoopThreadPool::get_all_loops() const {
  if (loops_.empty()) {
    return {base_loop_};
  }
  return loops_;
}

}  // namespace cppkit::net