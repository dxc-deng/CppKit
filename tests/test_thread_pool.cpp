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
  EXPECT_EQ(value.get(), 42);

  auto failing = pool.submit([]() -> int {
    throw std::runtime_error("submit boom");
  });
  bool threw = false;
  try {
    (void)failing.get();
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
  std::thread producer([&] { posted.store(pool.post([] {})); });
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

TEST(ThreadPool, RejectsAfterShutdown) {
  ThreadPool pool(1);
  pool.shutdown();

  EXPECT_FALSE(pool.post([] {}));
  bool threw = false;
  try {
    (void)pool.submit([] { return 1; });
  } catch (const ThreadPoolRejected&) {
    threw = true;
  }
  EXPECT_TRUE(threw);
  EXPECT_FALSE(pool.running());
}

TEST(ThreadPool, ConcurrentSubmitStress) {
  ThreadPool pool(4);
  std::vector<std::future<int>> futures;
  futures.reserve(500);

  for (int i = 0; i < 500; ++i) {
    futures.push_back(pool.submit([i] { return i; }));
  }

  long long sum = 0;
  for (auto& future : futures) {
    sum += future.get();
  }
  EXPECT_EQ(sum, 500LL * 499LL / 2LL);
  pool.shutdown(true);
}
