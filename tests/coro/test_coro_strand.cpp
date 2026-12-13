#include "TestHarness.h"

#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Strand.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace cppkit::coro;
using namespace std::chrono_literals;

namespace {

void wait_until(const std::function<bool()>& predicate, const char* what) {
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (!predicate()) {
    if (std::chrono::steady_clock::now() > deadline) {
      throw std::runtime_error(std::string("timeout waiting until ") + what);
    }
    std::this_thread::sleep_for(1ms);
  }
}

Task<int> delayed_value(Strand& strand) {
  co_await sleep_for(strand, 1ms);
  co_return 42;
}

}  // namespace

TEST(CoroStrand, SerializesTasksFromManyProducers) {
  ThreadPoolRuntime runtime(4);
  Strand strand(runtime);
  std::atomic<int> active{0};
  std::atomic<int> max_active{0};
  std::atomic<int> completed{0};

  std::vector<std::thread> producers;
  for (int producer = 0; producer < 4; ++producer) {
    producers.emplace_back([&] {
      for (int i = 0; i < 50; ++i) {
        EXPECT_TRUE(strand.post([&] {
          const int current = active.fetch_add(1, std::memory_order_relaxed) + 1;
          int observed = max_active.load(std::memory_order_relaxed);
          while (observed < current &&
                 !max_active.compare_exchange_weak(observed, current)) {
          }
          std::this_thread::sleep_for(1ms);
          active.fetch_sub(1, std::memory_order_relaxed);
          completed.fetch_add(1, std::memory_order_relaxed);
        }));
      }
    });
  }
  for (auto& producer : producers) {
    producer.join();
  }

  wait_until([&] { return completed.load() == 200; }, "strand completion");
  EXPECT_EQ(max_active.load(), 1);
}

TEST(CoroStrand, AllowsReentrantPost) {
  ThreadPoolRuntime runtime(2);
  Strand strand(runtime);
  std::atomic<int> completed{0};

  EXPECT_TRUE(strand.post([&] {
    EXPECT_TRUE(strand.is_in_strand());
    EXPECT_TRUE(strand.post([&] { completed.fetch_add(1, std::memory_order_relaxed); }));
  }));

  wait_until([&] { return completed.load() == 1; }, "reentrant strand task");
}

TEST(CoroStrand, RunsCoroutineOnStrand) {
  ThreadPoolRuntime runtime(2);
  Strand strand(runtime);
  EXPECT_EQ(sync_wait(strand, delayed_value(strand)), 42);
}

TEST(CoroStrand, ScheduleAfterPostsToStrand) {
  ThreadPoolRuntime runtime(2);
  Strand strand(runtime);
  std::atomic<int> completed{0};

  auto handle = strand.schedule_after(5ms, [&] {
    EXPECT_TRUE(strand.is_in_strand());
    completed.fetch_add(1, std::memory_order_relaxed);
  });
  EXPECT_TRUE(handle.valid());

  wait_until([&] { return completed.load() == 1; }, "scheduled strand task");
}
