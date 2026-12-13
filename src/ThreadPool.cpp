#include <cppkit/ThreadPool.h>

#include "common/PlatformUtil.h"

#include <algorithm>
#include <cassert>
#include <exception>
#include <mutex>
#include <utility>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace cppkit {
namespace {

thread_local ThreadPool* t_current_pool = nullptr;
std::atomic<std::uint64_t> g_next_worker_version{1};

class ScopedPool {
 public:
  explicit ScopedPool(ThreadPool* pool) noexcept : previous_(t_current_pool) {
    t_current_pool = pool;
  }

  ~ScopedPool() { t_current_pool = previous_; }

 private:
  ThreadPool* previous_;
};

inline void cpu_relax() noexcept {
#if defined(_MSC_VER)
  _mm_pause();
#elif defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#else
  std::this_thread::yield();
#endif
}

constexpr int kIdleSpinRounds = 1024;

}  // namespace

struct ThreadPool::Worker {
  explicit Worker(std::size_t worker_index) : index(worker_index) {}

  std::mutex mutex;
  std::condition_variable cv;
  std::deque<Entry> high_tasks;
  std::deque<Entry> normal_tasks;
  std::deque<Entry> low_tasks;
  std::atomic<bool> retired{false};
  std::atomic<bool> exited{false};
  std::size_t index = 0;
  std::thread thread;
};

ThreadPool::ThreadPool() : ThreadPool(Options{}) {}

ThreadPool::ThreadPool(Options options)
    : queue_capacity_(options.queue_capacity),
      overflow_(options.overflow),
      queue_policy_(options.queue_policy),
      name_(std::move(options.name)),
      error_handler_(std::move(options.error_handler)) {
  const std::size_t initial = options.thread_count == 0
                                  ? std::max<std::size_t>(
                                        1, std::thread::hardware_concurrency())
                                  : options.thread_count;
  desired_threads_.store(initial, std::memory_order_release);

  std::lock_guard<std::mutex> lock(workers_mutex_);
  add_workers_locked(initial);
}

ThreadPool::ThreadPool(std::size_t thread_count, std::size_t queue_capacity, std::string name)
    : ThreadPool(Options{thread_count, queue_capacity, OverflowPolicy::k_block,
                         QueuePolicy::k_fifo, std::move(name), {}}) {}

ThreadPool::~ThreadPool() { shutdown(true); }

bool ThreadPool::post(Task task) { return post(std::move(task), Priority::k_normal); }

bool ThreadPool::post(Task task, Priority priority) {
  return static_cast<bool>(enqueue(std::move(task), 0, {}, priority));
}

Status ThreadPool::try_post(Task task, Priority priority) {
  return enqueue(std::move(task), 0, {}, priority);
}

std::uint64_t ThreadPool::post_cancellable(Task task) {
  return post_cancellable(std::move(task), Priority::k_normal);
}

std::uint64_t ThreadPool::post_cancellable(Task task, Priority priority) {
  return post_cancellable(std::move(task), {}, priority);
}

std::uint64_t ThreadPool::post_cancellable(Task task, std::function<void()> on_cancel,
                                           Priority priority) {
  const std::uint64_t id = next_task_id_.fetch_add(1, std::memory_order_relaxed);
  if (!enqueue(std::move(task), id, std::move(on_cancel), priority)) {
    return 0;
  }
  return id;
}

bool ThreadPool::begin_post() {
  posters_.fetch_add(1, std::memory_order_acq_rel);
  if (stopping_.load(std::memory_order_acquire)) {
    posters_.fetch_sub(1, std::memory_order_acq_rel);
    return false;
  }
  return true;
}

void ThreadPool::end_post() { posters_.fetch_sub(1, std::memory_order_acq_rel); }

bool ThreadPool::reserve_slot() {
  if (queue_capacity_ == 0) {
    queued_total_.fetch_add(1, std::memory_order_acq_rel);
    return true;
  }

  std::size_t current = queued_total_.load(std::memory_order_acquire);
  while (true) {
    if (stopping_.load(std::memory_order_acquire)) {
      return false;
    }
    if (current < queue_capacity_) {
      if (queued_total_.compare_exchange_weak(current, current + 1,
                                              std::memory_order_acq_rel,
                                              std::memory_order_acquire)) {
        return true;
      }
      continue;
    }
    if (overflow_ == OverflowPolicy::k_reject) {
      return false;
    }
    queued_total_.wait(current, std::memory_order_acquire);
    current = queued_total_.load(std::memory_order_acquire);
  }
}

void ThreadPool::note_dequeued() {
  const std::size_t previous = queued_total_.fetch_sub(1, std::memory_order_acq_rel);
  assert(previous > 0);
  if (queue_capacity_ > 0) {
    queued_total_.notify_one();
  }
}

ThreadPool::WorkerView ThreadPool::worker_view() const {
  struct Cache {
    const ThreadPool* pool = nullptr;
    std::uint64_t version = 0;
    std::shared_ptr<const std::vector<Worker*>> snapshot;
  };

  thread_local Cache cache;
  const std::uint64_t version = worker_version_.load(std::memory_order_acquire);
  if (cache.pool != this || cache.version != version) {
    cache.snapshot = worker_snapshot_.load(std::memory_order_acquire);
    cache.pool = this;
    cache.version = version;
  }
  if (!cache.snapshot) {
    return {};
  }
  return {cache.snapshot->data(), cache.snapshot->size()};
}

bool ThreadPool::push_to_worker(Entry& entry, Priority priority) {
  const WorkerView view = worker_view();
  if (view.size == 0) {
    return false;
  }

  const std::size_t count = view.size;
  thread_local std::size_t cursor =
      std::hash<std::thread::id>{}(std::this_thread::get_id());
  const std::size_t start = cursor++;
  for (std::size_t i = 0; i < count; ++i) {
    Worker* worker = view.data[(start + i) % count];
    {
      std::lock_guard<std::mutex> lock(worker->mutex);
      if (worker->retired.load(std::memory_order_relaxed) ||
          worker->exited.load(std::memory_order_relaxed)) {
        continue;
      }

      switch (priority) {
        case Priority::k_high:
          worker->high_tasks.push_back(std::move(entry));
          break;
        case Priority::k_low:
          worker->low_tasks.push_back(std::move(entry));
          break;
        case Priority::k_normal:
        default:
          worker->normal_tasks.push_back(std::move(entry));
          break;
      }
    }
    worker->cv.notify_one();
    return true;
  }
  return false;
}

Status ThreadPool::enqueue(Task task, std::uint64_t id,
                           std::function<void()> on_cancel, Priority priority) {
  if (!begin_post()) {
    rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
    return cppkit::fail(cppkit::errc::k_shutdown, name_ + " is shutting down");
  }

  if (!reserve_slot()) {
    end_post();
    rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
    if (stopping_.load(std::memory_order_acquire)) {
      return cppkit::fail(cppkit::errc::k_shutdown, name_ + " is shutting down");
    }
    return cppkit::fail(cppkit::errc::k_overflow, name_ + " queue is full");
  }

  Entry entry{id, std::move(task), std::move(on_cancel)};
  if (!push_to_worker(entry, priority)) {
    note_dequeued();
    end_post();
    rejected_tasks_.fetch_add(1, std::memory_order_relaxed);
    return cppkit::fail(cppkit::errc::k_rejected, name_ + " has no accepting worker");
  }

  end_post();
  return cppkit::ok();
}

bool ThreadPool::pop_own(Worker* worker, Entry* entry) {
  std::lock_guard<std::mutex> lock(worker->mutex);
  if (!worker->high_tasks.empty()) {
    *entry = std::move(worker->high_tasks.front());
    worker->high_tasks.pop_front();
    return true;
  }
  if (!worker->normal_tasks.empty()) {
    if (queue_policy_ == QueuePolicy::k_lifo) {
      *entry = std::move(worker->normal_tasks.back());
      worker->normal_tasks.pop_back();
    } else {
      *entry = std::move(worker->normal_tasks.front());
      worker->normal_tasks.pop_front();
    }
    return true;
  }
  if (!worker->low_tasks.empty()) {
    *entry = std::move(worker->low_tasks.front());
    worker->low_tasks.pop_front();
    return true;
  }
  return false;
}

bool ThreadPool::steal(Worker* worker, Entry* entry) {
  const WorkerView view = worker_view();
  if (view.size <= 1) {
    return false;
  }

  const std::size_t count = view.size;
  const std::size_t start = worker->index % count;
  for (std::size_t i = 1; i < count; ++i) {
    Worker* victim = view.data[(start + i) % count];
    if (victim == worker) {
      continue;
    }

    std::lock_guard<std::mutex> lock(victim->mutex);
    if (!victim->high_tasks.empty()) {
      *entry = std::move(victim->high_tasks.front());
      victim->high_tasks.pop_front();
      return true;
    }
    if (!victim->normal_tasks.empty()) {
      *entry = std::move(victim->normal_tasks.front());
      victim->normal_tasks.pop_front();
      return true;
    }
    if (!victim->low_tasks.empty()) {
      *entry = std::move(victim->low_tasks.front());
      victim->low_tasks.pop_front();
      return true;
    }
  }
  return false;
}

bool ThreadPool::cancel(std::uint64_t id) {
  if (id == 0) {
    return false;
  }

  std::function<void()> on_cancel;
  bool removed = false;

  const auto remove_from = [id, &on_cancel](std::deque<Entry>* queue) {
    const auto it = std::find_if(queue->begin(), queue->end(),
                                 [id](const Entry& entry) { return entry.id == id; });
    if (it == queue->end()) {
      return false;
    }
    on_cancel = std::move(it->on_cancel);
    queue->erase(it);
    return true;
  };

  const WorkerView view = worker_view();
  for (std::size_t i = 0; i < view.size; ++i) {
    Worker* worker = view.data[i];
    std::lock_guard<std::mutex> lock(worker->mutex);
    if (remove_from(&worker->high_tasks) || remove_from(&worker->normal_tasks) ||
        remove_from(&worker->low_tasks)) {
      removed = true;
      break;
    }
  }

  if (!removed) {
    return false;
  }

  note_dequeued();
  cancelled_tasks_.fetch_add(1, std::memory_order_relaxed);
  if (on_cancel) {
    on_cancel();
  }
  return true;
}

std::uint64_t ThreadPool::schedule_after(std::chrono::milliseconds delay, Task task) {
  ensure_timer_thread();

  if (delay < std::chrono::milliseconds(0)) {
    delay = std::chrono::milliseconds(0);
  }
  const std::uint64_t id = next_timer_id_.fetch_add(1, std::memory_order_relaxed);
  auto entry = std::make_shared<TimerEntry>();
  entry->id = id;
  entry->task = std::move(task);

  {
    std::lock_guard<std::mutex> lock(timer_mutex_);
    if (timer_stopping_) {
      return 0;
    }
    const auto iterator = timers_.emplace(Clock::now() + delay, entry);
    entry->iterator = iterator;
    active_timers_[id] = std::move(entry);
  }
  timer_cv_.notify_all();
  return id;
}

Result<std::uint64_t> ThreadPool::try_schedule_after(std::chrono::milliseconds delay,
                                                     Task task) {
  const std::uint64_t id = schedule_after(delay, std::move(task));
  if (id == 0) {
    return cppkit::fail(cppkit::errc::k_shutdown, name_ + " is shutting down");
  }
  return id;
}

bool ThreadPool::cancel_timer(std::uint64_t id) {
  if (id == 0) {
    return false;
  }
  std::lock_guard<std::mutex> lock(timer_mutex_);
  const auto it = active_timers_.find(id);
  if (it == active_timers_.end()) {
    return false;
  }
  const TimerPtr entry = it->second;
  entry->canceled = true;
  timers_.erase(entry->iterator);
  active_timers_.erase(it);
  return true;
}

void ThreadPool::ensure_timer_thread() {
  std::lock_guard<std::mutex> lock(timer_mutex_);
  if (!timer_thread_started_ && !timer_stopping_) {
    timer_thread_started_ = true;
    timer_thread_ = std::thread([this] { timer_loop(); });
  }
}

void ThreadPool::timer_loop() {
  while (true) {
    std::unique_lock<std::mutex> lock(timer_mutex_);
    if (timer_stopping_) {
      break;
    }
    if (timers_.empty()) {
      timer_cv_.wait(lock, [this] { return timer_stopping_ || !timers_.empty(); });
      continue;
    }

    const Clock::time_point when = timers_.begin()->first;
    if (timer_cv_.wait_until(lock, when) != std::cv_status::timeout) {
      if (timer_stopping_) {
        break;
      }
      continue;
    }

    const Clock::time_point now = Clock::now();
    std::vector<TimerPtr> expired;
    while (!timers_.empty() && timers_.begin()->first <= now) {
      TimerPtr entry = timers_.begin()->second;
      timers_.erase(timers_.begin());
      active_timers_.erase(entry->id);
      if (!entry->canceled) {
        expired.push_back(std::move(entry));
      }
    }
    lock.unlock();

    for (auto& entry : expired) {
      (void)post(std::move(entry->task));
    }
  }
}

void ThreadPool::publish_workers_locked() {
  auto snapshot = std::make_shared<std::vector<Worker*>>();
  snapshot->reserve(workers_.size());
  for (const auto& worker : workers_) {
    snapshot->push_back(worker.get());
  }
  worker_snapshot_.store(std::shared_ptr<const std::vector<Worker*>>(std::move(snapshot)),
                         std::memory_order_release);
  worker_version_.store(g_next_worker_version.fetch_add(1, std::memory_order_relaxed),
                        std::memory_order_release);
}

void ThreadPool::add_workers_locked(std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    if (stopping_.load(std::memory_order_acquire)) {
      return;
    }

    auto worker = std::make_unique<Worker>(
        next_worker_index_.fetch_add(1, std::memory_order_relaxed));
    Worker* raw = worker.get();
    workers_.push_back(std::move(worker));
    publish_workers_locked();

    alive_threads_.fetch_add(1, std::memory_order_acq_rel);
    try {
      raw->thread = std::thread([this, raw] { worker_loop(raw); });
    } catch (...) {
      alive_threads_.fetch_sub(1, std::memory_order_acq_rel);
      raw->exited.store(true, std::memory_order_release);
      workers_.pop_back();
      publish_workers_locked();
      throw;
    }
  }
}

void ThreadPool::retarget_workers_locked(std::size_t count) {
  for (auto it = workers_.rbegin(); it != workers_.rend() && count > 0; ++it) {
    Worker* worker = it->get();
    bool retired = false;
    {
      std::lock_guard<std::mutex> lock(worker->mutex);
      if (!worker->retired.load(std::memory_order_relaxed) &&
          !worker->exited.load(std::memory_order_relaxed)) {
        worker->retired.store(true, std::memory_order_release);
        retired = true;
        --count;
      }
    }
    if (retired) {
      worker->cv.notify_all();
    }
  }
}

void ThreadPool::set_thread_count(std::size_t count) {
  if (count == 0) {
    count = 1;
  }

  std::lock_guard<std::mutex> join_lock(join_mutex_);
  if (stopping_.load(std::memory_order_acquire)) {
    return;
  }

  desired_threads_.store(count, std::memory_order_release);

  std::lock_guard<std::mutex> workers_lock(workers_mutex_);
  std::size_t active = 0;
  for (const auto& worker : workers_) {
    if (!worker->retired.load(std::memory_order_relaxed) &&
        !worker->exited.load(std::memory_order_relaxed)) {
      ++active;
    }
  }

  if (count > active) {
    add_workers_locked(count - active);
  } else if (count < active) {
    retarget_workers_locked(active - count);
  }
}

void ThreadPool::clear_queues() {
  std::size_t cleared = 0;
  const WorkerView view = worker_view();
  for (std::size_t i = 0; i < view.size; ++i) {
    Worker* worker = view.data[i];
    std::lock_guard<std::mutex> lock(worker->mutex);
    cleared += worker->high_tasks.size() + worker->normal_tasks.size() +
               worker->low_tasks.size();
    worker->high_tasks.clear();
    worker->normal_tasks.clear();
    worker->low_tasks.clear();
  }

  if (cleared > 0) {
    const std::size_t previous = queued_total_.fetch_sub(cleared, std::memory_order_acq_rel);
    assert(previous >= cleared);
    (void)previous;
    if (queue_capacity_ > 0) {
      queued_total_.notify_all();
    }
  }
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

  std::lock_guard<std::mutex> workers_lock(workers_mutex_);
  for (auto& worker : workers_) {
    if (worker->thread.joinable()) {
      worker->thread.join();
    }
  }
  if (timer_thread_.joinable()) {
    timer_thread_.join();
  }
  joined_ = true;
}

void ThreadPool::wait_idle() {
  if (in_worker_thread()) {
    throw std::logic_error("ThreadPool::wait_idle must not run on a worker thread");
  }

  idle_waiters_.fetch_add(1, std::memory_order_acq_rel);
  {
    std::unique_lock<std::mutex> lock(idle_mutex_);
    idle_cv_.wait(lock, [this] {
      return queued_total_.load(std::memory_order_acquire) == 0 &&
             active_tasks_.load(std::memory_order_acquire) == 0;
    });
  }
  idle_waiters_.fetch_sub(1, std::memory_order_acq_rel);
}

bool ThreadPool::running() const {
  return !stopping_.load(std::memory_order_acquire);
}

bool ThreadPool::in_worker_thread() const noexcept { return t_current_pool == this; }

std::size_t ThreadPool::worker_count() const {
  return alive_threads_.load(std::memory_order_acquire);
}

std::size_t ThreadPool::pending_tasks() const {
  return queued_total_.load(std::memory_order_acquire);
}

std::size_t ThreadPool::active_tasks() const {
  return active_tasks_.load(std::memory_order_acquire);
}

ThreadPoolMetrics ThreadPool::metrics() const {
  return ThreadPoolMetrics{
      desired_threads_.load(std::memory_order_relaxed),
      alive_threads_.load(std::memory_order_acquire),
      queued_total_.load(std::memory_order_acquire),
      active_tasks_.load(std::memory_order_acquire),
      completed_tasks_.load(std::memory_order_relaxed),
      rejected_tasks_.load(std::memory_order_relaxed),
      cancelled_tasks_.load(std::memory_order_relaxed),
  };
}

void ThreadPool::stop_workers(bool drain) {
  stopping_.store(true, std::memory_order_release);
  discard_.store(!drain, std::memory_order_release);

  // Release producers blocked on a full queue, then wait for in-flight posts.
  queued_total_.notify_all();
  while (posters_.load(std::memory_order_acquire) != 0) {
    std::this_thread::yield();
  }

  if (!drain) {
    clear_queues();
  }

  {
    std::lock_guard<std::mutex> lock(timer_mutex_);
    timer_stopping_ = true;
    timers_.clear();
    active_timers_.clear();
  }
  timer_cv_.notify_all();

  const WorkerView view = worker_view();
  for (std::size_t i = 0; i < view.size; ++i) {
    Worker* worker = view.data[i];
    // Notify while holding the worker mutex: otherwise a worker that checked
    // its predicate and has not entered wait() yet can miss the wakeup.
    std::lock_guard<std::mutex> lock(worker->mutex);
    worker->cv.notify_all();
  }
}

void ThreadPool::worker_loop(Worker* worker) {
  set_thread_name(worker->index);
  ScopedPool current_pool(this);

  const auto finish_task = [this] {
    completed_tasks_.fetch_add(1, std::memory_order_relaxed);
    const std::size_t active = active_tasks_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (active == 0 && queued_total_.load(std::memory_order_acquire) == 0 &&
        idle_waiters_.load(std::memory_order_acquire) > 0) {
      std::lock_guard<std::mutex> lock(idle_mutex_);
      idle_cv_.notify_all();
    }
  };

  while (true) {
    if (stopping_.load(std::memory_order_acquire) &&
        discard_.load(std::memory_order_acquire)) {
      break;
    }

    Entry entry;
    const bool retired = worker->retired.load(std::memory_order_acquire);
    bool has_work = pop_own(worker, &entry);

    // Keep a worker hot for a short while before blocking. Without this,
    // every task submitted to a sleeping worker pays a futex wakeup.
    for (int spin = 0; !has_work && !retired && spin < kIdleSpinRounds; ++spin) {
      if ((spin & 31) == 0) {
        has_work = pop_own(worker, &entry);
      }
      if (!has_work) {
        cpu_relax();
      }
    }

    if (!has_work && !retired) {
      has_work = steal(worker, &entry);
    }

    if (!has_work) {
      if (stopping_.load(std::memory_order_acquire) || retired) {
        break;
      }

      std::unique_lock<std::mutex> lock(worker->mutex);
      worker->cv.wait(lock, [this, worker] {
        return stopping_.load(std::memory_order_acquire) ||
               worker->retired.load(std::memory_order_acquire) ||
               !worker->high_tasks.empty() || !worker->normal_tasks.empty() ||
               !worker->low_tasks.empty();
      });
      continue;
    }

    // Increment before publishing the dequeue so wait_idle() cannot observe
    // queued == 0 and active == 0 while this task is about to run.
    active_tasks_.fetch_add(1, std::memory_order_acq_rel);
    note_dequeued();

    try {
      entry.task();
    } catch (...) {
      if (error_handler_) {
        try {
          error_handler_(std::current_exception());
        } catch (...) {
        }
      }
    }

    finish_task();
  }

  worker->exited.store(true, std::memory_order_release);
  alive_threads_.fetch_sub(1, std::memory_order_acq_rel);
}

void ThreadPool::set_thread_name(std::size_t index) noexcept {
  const std::string name = name_ + "-" + std::to_string(index);
  detail::set_current_thread_name(name);
}

}  // namespace cppkit
