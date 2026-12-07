#include <cppkit/ThreadPool.h>

#include "common/PlatformUtil.h"

#include <algorithm>
#include <exception>
#include <mutex>
#include <utility>

namespace cppkit {
namespace {

thread_local ThreadPool* t_current_pool = nullptr;

class ScopedPool {
 public:
  explicit ScopedPool(ThreadPool* pool) noexcept : previous_(t_current_pool) {
    t_current_pool = pool;
  }

  ~ScopedPool() { t_current_pool = previous_; }

 private:
  ThreadPool* previous_;
};

}  // namespace

ThreadPool::ThreadPool() : ThreadPool(Options{}) {}

ThreadPool::ThreadPool(Options options)
    : thread_count_(options.thread_count == 0
                        ? std::max<std::size_t>(1, std::thread::hardware_concurrency())
                        : options.thread_count),
      queue_capacity_(options.queue_capacity),
      overflow_(options.overflow),
      name_(std::move(options.name)),
      error_handler_(std::move(options.error_handler)) {
  workers_.reserve(thread_count_);
  for (std::size_t index = 0; index < thread_count_; ++index) {
    workers_.emplace_back([this, index] { worker_loop(index); });
  }
}

ThreadPool::ThreadPool(std::size_t thread_count, std::size_t queue_capacity, std::string name)
    : ThreadPool(Options{thread_count, queue_capacity, OverflowPolicy::k_block, std::move(name),
                         {}}) {}

ThreadPool::~ThreadPool() { shutdown(true); }

bool ThreadPool::post(Task task) {
  std::unique_lock<std::mutex> lock(mutex_);
  if (stopping_) {
    return false;
  }

  if (queue_capacity_ > 0 && tasks_.size() >= queue_capacity_) {
    if (overflow_ == OverflowPolicy::k_reject) {
      return false;
    }
    space_available_.wait(lock, [this] {
      return stopping_ || tasks_.size() < queue_capacity_;
    });
    if (stopping_) {
      return false;
    }
  }

  tasks_.push_back(std::move(task));
  work_available_.notify_one();
  return true;
}

void ThreadPool::shutdown(bool drain) {
  stop_workers(drain);

  if (in_worker_thread()) {
    return;
  }

  std::lock_guard<std::mutex> join_lock(join_mutex_);
  if (joined_) {
    return;
  }
  for (auto& worker : workers_) {
    if (worker.joinable()) {
      worker.join();
    }
  }
  joined_ = true;
}

void ThreadPool::wait_idle() {
  if (in_worker_thread()) {
    throw std::logic_error("ThreadPool::wait_idle must not run on a worker thread");
  }

  std::unique_lock<std::mutex> lock(mutex_);
  idle_.wait(lock, [this] { return tasks_.empty() && active_tasks_ == 0; });
}

bool ThreadPool::running() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return !stopping_;
}

bool ThreadPool::in_worker_thread() const noexcept { return t_current_pool == this; }

std::size_t ThreadPool::pending_tasks() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return tasks_.size();
}

std::size_t ThreadPool::active_tasks() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return active_tasks_;
}

void ThreadPool::stop_workers(bool drain) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    if (!drain) {
      tasks_.clear();
    }
  }
  work_available_.notify_all();
  space_available_.notify_all();
  idle_.notify_all();
}

void ThreadPool::worker_loop(std::size_t index) {
  set_thread_name(index);
  ScopedPool current_pool(this);

  while (true) {
    Task task;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      work_available_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
      if (tasks_.empty()) {
        if (stopping_) {
          return;
        }
        continue;
      }
      task = std::move(tasks_.front());
      tasks_.pop_front();
      ++active_tasks_;
    }

    space_available_.notify_one();

    try {
      task();
    } catch (...) {
      if (error_handler_) {
        try {
          error_handler_(std::current_exception());
        } catch (...) {
        }
      }
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      --active_tasks_;
      if (tasks_.empty() && active_tasks_ == 0) {
        idle_.notify_all();
      }
    }
  }
}

void ThreadPool::set_thread_name(std::size_t index) noexcept {
  const std::string name = name_ + "-" + std::to_string(index);
  detail::set_current_thread_name(name);
}

}  // namespace cppkit
