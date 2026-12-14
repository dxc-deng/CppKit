#include "TestHarness.h"

#include <cppkit/ThreadPool.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace cppkit;
using namespace std::chrono_literals;

namespace {

void wait_for_flag(std::condition_variable& cv, std::mutex& mutex, bool& flag,
                   const char* what) {
  std::unique_lock<std::mutex> lock(mutex);
  if (!cv.wait_for(lock, 5s, [&] { return flag; })) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
}

template <typename Predicate>
void wait_until(Predicate predicate, const char* what,
                std::chrono::milliseconds timeout = 2s) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!predicate()) {
    if (std::chrono::steady_clock::now() > deadline) {
      throw std::runtime_error(std::string("timeout waiting until ") + what);
    }
    std::this_thread::sleep_for(1ms);
  }
}

}  // namespace

TEST(ThreadPool, PostRunsAllTasks) {
  ThreadPool pool(4);
  std::atomic<int> count{0};

  for (int i = 0; i < 200; ++i) {
    EXPECT_TRUE(pool.post([&] { count.fetch_add(1, std::memory_order_relaxed); }));
  }
  pool.wait_idle();
  EXPECT_EQ(count.load(), 200);
  pool.shutdown();
}

TEST(ThreadPool, SubmitReturnsValueAndException) {
  ThreadPool pool(2);

  auto value = pool.submit([](int a, int b) { return a + b; }, 20, 22);
  EXPECT_TRUE(value.has_value());
  EXPECT_EQ(value->get(), 42);

  auto failing = pool.submit([]() -> int {
    throw std::runtime_error("submit boom");
  });
  EXPECT_TRUE(failing.has_value());
  bool threw = false;
  try {
    (void)failing->get();
  } catch (const std::runtime_error&) {
    threw = true;
  }
  EXPECT_TRUE(threw);
  pool.shutdown();
}

TEST(ThreadPool, BoundedQueueRejectsWhenFull) {
  ThreadPool::Options options;
  options.thread_count = 1;
  options.queue_capacity = 1;
  options.overflow = ThreadPool::OverflowPolicy::k_reject;
  ThreadPool pool(options);

  std::mutex mutex;
  std::condition_variable gate;
  bool started = false;
  bool release = false;

  EXPECT_TRUE(pool.post([&] {
    std::unique_lock<std::mutex> lock(mutex);
    started = true;
    gate.notify_all();
    gate.wait(lock, [&] { return release; });
  }));

  wait_for_flag(gate, mutex, started, "first task start");
  EXPECT_TRUE(pool.post([] {}));
  EXPECT_FALSE(pool.post([] {}));

  {
    std::lock_guard<std::mutex> lock(mutex);
    release = true;
  }
  gate.notify_all();
  pool.shutdown(true);
}

TEST(ThreadPool, BoundedQueueBlocksWhenFull) {
  ThreadPool::Options options;
  options.thread_count = 1;
  options.queue_capacity = 1;
  options.overflow = ThreadPool::OverflowPolicy::k_block;
  ThreadPool pool(options);

  std::mutex mutex;
  std::condition_variable gate;
  bool started = false;
  bool release = false;

  EXPECT_TRUE(pool.post([&] {
    std::unique_lock<std::mutex> lock(mutex);
    started = true;
    gate.notify_all();
    gate.wait(lock, [&] { return release; });
  }));

  wait_for_flag(gate, mutex, started, "blocking task start");
  EXPECT_TRUE(pool.post([] {}));

  std::atomic<bool> posted{false};
  std::thread producer([&] { posted.store(pool.post([] {}).has_value()); });
  std::this_thread::sleep_for(50ms);
  EXPECT_FALSE(posted.load());

  {
    std::lock_guard<std::mutex> lock(mutex);
    release = true;
  }
  gate.notify_all();
  producer.join();
  EXPECT_TRUE(posted.load());
  pool.shutdown(true);
}

TEST(ThreadPool, ShutdownDrainsQueuedTasks) {
  ThreadPool pool(2);
  std::atomic<int> count{0};

  for (int i = 0; i < 100; ++i) {
    EXPECT_TRUE(pool.post([&] { count.fetch_add(1, std::memory_order_relaxed); }));
  }
  pool.shutdown(true);
  EXPECT_EQ(count.load(), 100);
}

TEST(ThreadPool, ShutdownDiscardsQueuedTasks) {
  ThreadPool pool(1);
  std::mutex mutex;
  std::condition_variable gate;
  bool started = false;
  bool release = false;
  std::atomic<int> completed{0};

  EXPECT_TRUE(pool.post([&] {
    std::unique_lock<std::mutex> lock(mutex);
    started = true;
    gate.notify_all();
    gate.wait(lock, [&] { return release; });
    completed.fetch_add(1, std::memory_order_relaxed);
  }));

  wait_for_flag(gate, mutex, started, "discard task start");
  EXPECT_TRUE(pool.post([&] { completed.fetch_add(1, std::memory_order_relaxed); }));
  EXPECT_TRUE(pool.post([&] { completed.fetch_add(1, std::memory_order_relaxed); }));

  std::thread stopper([&] { pool.shutdown(false); });
  std::this_thread::sleep_for(20ms);
  {
    std::lock_guard<std::mutex> lock(mutex);
    release = true;
  }
  gate.notify_all();
  stopper.join();

  EXPECT_EQ(completed.load(), 1);
}

TEST(ThreadPool, TryOperationsReportStructuredErrors) {
  ThreadPool pool(1);
  pool.shutdown();

  auto post_result = pool.post([] {});
  EXPECT_FALSE(post_result.has_value());
  EXPECT_EQ(post_result.error().code(), make_error_code(errc::k_shutdown));

  auto submit_result = pool.submit([] { return 1; });
  EXPECT_FALSE(submit_result.has_value());
  EXPECT_EQ(submit_result.error().code(), make_error_code(errc::k_shutdown));

  auto timer = pool.schedule_after(1ms, [] {});
  EXPECT_FALSE(timer.has_value());
  EXPECT_EQ(timer.error().code(), make_error_code(errc::k_shutdown));
}

TEST(ThreadPool, TryPostReportsOverflow) {
  ThreadPool::Options options;
  options.thread_count = 1;
  options.queue_capacity = 1;
  options.overflow = ThreadPool::OverflowPolicy::k_reject;
  ThreadPool pool(options);

  std::promise<void> gate;
  auto gate_future = gate.get_future();
  std::promise<void> started;
  auto started_future = started.get_future();

  EXPECT_TRUE(pool.post([&] {
    started.set_value();
    gate_future.wait();
  }));
  if (started_future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for worker");
  }

  EXPECT_TRUE(pool.post([] {}));
  auto overflow = pool.post([] {});
  EXPECT_FALSE(overflow.has_value());
  EXPECT_EQ(overflow.error().code(), make_error_code(errc::k_overflow));

  gate.set_value();
  pool.shutdown(true);
}

TEST(ThreadPool, RejectsAfterShutdown) {
  ThreadPool pool(1);
  pool.shutdown();

  EXPECT_FALSE(pool.post([] {}));
  auto submit = pool.submit([] { return 1; });
  EXPECT_FALSE(submit.has_value());
  EXPECT_EQ(submit.error().code(), make_error_code(errc::k_shutdown));
  EXPECT_FALSE(pool.running());
}

TEST(ThreadPool, ConcurrentSubmitStress) {
  ThreadPool pool(4);
  std::vector<std::future<int>> futures;
  futures.reserve(500);

  for (int i = 0; i < 500; ++i) {
    auto future = pool.submit([i] { return i; });
    EXPECT_TRUE(future.has_value());
    futures.push_back(std::move(*future));
  }

  long long sum = 0;
  for (auto& future : futures) {
    sum += future.get();
  }
  EXPECT_EQ(sum, 500LL * 499LL / 2LL);
  pool.shutdown(true);
}

TEST(ThreadPool, MetricsTrackCompletedTasks) {
  ThreadPool pool(2);
  for (int i = 0; i < 50; ++i) {
    EXPECT_TRUE(pool.post([] {}));
  }
  pool.wait_idle();

  const ThreadPoolMetrics metrics = pool.metrics();
  EXPECT_EQ(metrics.thread_count, std::size_t{2});
  EXPECT_EQ(metrics.worker_count, std::size_t{2});
  EXPECT_EQ(metrics.pending_tasks, std::size_t{0});
  EXPECT_EQ(metrics.active_tasks, std::size_t{0});
  EXPECT_EQ(metrics.completed_tasks, std::uint64_t{50});
  EXPECT_EQ(metrics.rejected_tasks, std::uint64_t{0});
}

TEST(ThreadPool, MetricsTrackRejections) {
  ThreadPool::Options options;
  options.thread_count = 1;
  options.queue_capacity = 1;
  options.overflow = ThreadPool::OverflowPolicy::k_reject;
  ThreadPool pool(options);

  std::promise<void> gate;
  auto gate_future = gate.get_future();
  std::promise<void> started;
  auto started_future = started.get_future();

  EXPECT_TRUE(pool.post([&] {
    started.set_value();
    gate_future.wait();
  }));
  if (started_future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for worker to start");
  }

  EXPECT_TRUE(pool.post([] {}));
  EXPECT_FALSE(pool.post([] {}));
  EXPECT_TRUE(pool.metrics().rejected_tasks >= 1);

  gate.set_value();
  pool.wait_idle();
}

TEST(ThreadPool, CancelQueuedTask) {
  ThreadPool pool(1);
  std::promise<void> gate;
  auto gate_future = gate.get_future();
  std::promise<void> started;
  auto started_future = started.get_future();

  EXPECT_TRUE(pool.post([&] {
    started.set_value();
    gate_future.wait();
  }));
  if (started_future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for worker to start");
  }
  EXPECT_EQ(pool.active_tasks(), std::size_t{1});

  auto cancellable = pool.submit_cancellable([] { return 7; });
  EXPECT_TRUE(cancellable.has_value());
  auto future = std::move(cancellable->first);
  const std::uint64_t id = cancellable->second;
  EXPECT_TRUE(id != 0);
  EXPECT_EQ(pool.pending_tasks(), std::size_t{1});
  EXPECT_TRUE(pool.cancel(id));

  bool cancelled = false;
  try {
    (void)future.get();
  } catch (const ThreadPoolCancelled&) {
    cancelled = true;
  }
  EXPECT_TRUE(cancelled);
  EXPECT_EQ(pool.cancelled_tasks(), std::uint64_t{1});

  gate.set_value();
  pool.wait_idle();
  EXPECT_EQ(pool.active_tasks(), std::size_t{0});
}

TEST(ThreadPool, CancelRunningTaskReturnsFalse) {
  ThreadPool pool(1);
  std::promise<void> gate;
  auto gate_future = gate.get_future();
  std::promise<void> started;
  auto started_future = started.get_future();

  auto cancellable = pool.submit_cancellable([&] {
    started.set_value();
    gate_future.wait();
    return 9;
  });
  EXPECT_TRUE(cancellable.has_value());
  auto future = std::move(cancellable->first);
  const std::uint64_t id = cancellable->second;
  if (started_future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for worker to start");
  }

  EXPECT_FALSE(pool.cancel(id));
  gate.set_value();
  EXPECT_EQ(future.get(), 9);
  pool.wait_idle();
}

TEST(ThreadPool, DynamicScaling) {
  ThreadPool pool(1);
  EXPECT_EQ(pool.thread_count(), std::size_t{1});
  EXPECT_EQ(pool.worker_count(), std::size_t{1});

  pool.set_thread_count(4);
  EXPECT_EQ(pool.thread_count(), std::size_t{4});
  wait_until([&] { return pool.worker_count() == 4; }, "worker growth");

  std::atomic<int> count{0};
  for (int i = 0; i < 40; ++i) {
    EXPECT_TRUE(pool.post([&] { count.fetch_add(1, std::memory_order_relaxed); }));
  }
  pool.wait_idle();
  EXPECT_EQ(count.load(), 40);

  pool.set_thread_count(1);
  EXPECT_EQ(pool.thread_count(), std::size_t{1});
  wait_until([&] { return pool.worker_count() == 1; }, "worker shrink");

  for (int i = 0; i < 10; ++i) {
    EXPECT_TRUE(pool.post([&] { count.fetch_add(1, std::memory_order_relaxed); }));
  }
  pool.wait_idle();
  EXPECT_EQ(count.load(), 50);
}

TEST(ThreadPool, ScheduleAfterRunsTask) {
  ThreadPool pool(2);
  std::promise<void> done;
  auto future = done.get_future();

  auto id = pool.schedule_after(20ms, [&] { done.set_value(); });
  EXPECT_TRUE(id.has_value());
  if (future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for scheduled task");
  }
  future.get();
}

TEST(ThreadPool, CancelScheduledTask) {
  ThreadPool pool(1);
  std::atomic<bool> ran{false};

  auto id = pool.schedule_after(100ms, [&] { ran.store(true); });
  EXPECT_TRUE(id.has_value());
  EXPECT_TRUE(pool.cancel_timer(*id));

  std::this_thread::sleep_for(150ms);
  EXPECT_FALSE(ran.load());
}

TEST(ThreadPool, SubmitAfterReturnsValue) {
  ThreadPool pool(2);
  auto future = pool.submit_after(10ms, [] { return 21; });
  EXPECT_TRUE(future.has_value());
  EXPECT_EQ(future->get(), 21);
}

TEST(ThreadPool, PriorityOrdering) {
  ThreadPool pool(1);
  std::promise<void> gate;
  auto gate_future = gate.get_future();
  std::promise<void> started;
  auto started_future = started.get_future();

  EXPECT_TRUE(pool.post([&] {
    started.set_value();
    gate_future.wait();
  }));
  if (started_future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for worker to start");
  }

  std::vector<int> order;
  EXPECT_TRUE(pool.post([&] { order.push_back(1); }, ThreadPool::Priority::k_low));
  EXPECT_TRUE(pool.post([&] { order.push_back(3); }, ThreadPool::Priority::k_high));
  EXPECT_TRUE(pool.post([&] { order.push_back(2); }, ThreadPool::Priority::k_normal));

  gate.set_value();
  pool.wait_idle();

  EXPECT_EQ(order.size(), std::size_t{3});
  EXPECT_EQ(order[0], 3);
  EXPECT_EQ(order[1], 2);
  EXPECT_EQ(order[2], 1);
}

TEST(ThreadPool, LifoQueuePolicy) {
  ThreadPool::Options options;
  options.thread_count = 1;
  options.queue_policy = ThreadPool::QueuePolicy::k_lifo;
  ThreadPool pool(options);

  std::promise<void> gate;
  auto gate_future = gate.get_future();
  std::promise<void> started;
  auto started_future = started.get_future();

  EXPECT_TRUE(pool.post([&] {
    started.set_value();
    gate_future.wait();
  }));
  if (started_future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for worker to start");
  }

  std::vector<int> order;
  EXPECT_TRUE(pool.post([&] { order.push_back(1); }));
  EXPECT_TRUE(pool.post([&] { order.push_back(2); }));

  gate.set_value();
  pool.wait_idle();

  EXPECT_EQ(order.size(), std::size_t{2});
  EXPECT_EQ(order[0], 2);
  EXPECT_EQ(order[1], 1);
}

TEST(ThreadPool, ConcurrentShutdownStopsProducers) {
  ThreadPool pool(4);
  std::atomic<bool> stop{false};
  std::atomic<int> posted{0};
  std::atomic<int> ran{0};

  std::vector<std::thread> producers;
  for (int i = 0; i < 4; ++i) {
    producers.emplace_back([&] {
      while (!stop.load(std::memory_order_relaxed)) {
        if (pool.post([&] { ran.fetch_add(1, std::memory_order_relaxed); })) {
          posted.fetch_add(1, std::memory_order_relaxed);
        }
      }
    });
  }

  std::this_thread::sleep_for(20ms);
  pool.shutdown(false);
  stop.store(true, std::memory_order_relaxed);
  for (auto& producer : producers) {
    producer.join();
  }

  EXPECT_FALSE(pool.running());
  EXPECT_TRUE(posted.load() >= ran.load());
}

TEST(ThreadPool, StealsTasksFromBlockedWorker) {
  ThreadPool pool(2);
  std::promise<void> gate;
  auto gate_future = gate.get_future();
  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<int> completed{0};

  // Round-robin starts at worker 0; this task blocks that worker.
  EXPECT_TRUE(pool.post([&] {
    started.set_value();
    gate_future.wait();
  }));
  if (started_future.wait_for(2s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for blocking task");
  }

  for (int i = 0; i < 20; ++i) {
    EXPECT_TRUE(pool.post([&] { completed.fetch_add(1, std::memory_order_relaxed); }));
  }

  // Worker 1 must steal the other half of the tasks while worker 0 is blocked.
  wait_until([&] { return completed.load() == 20; }, "work stealing");

  gate.set_value();
  pool.wait_idle();
  EXPECT_EQ(completed.load(), 20);
}
