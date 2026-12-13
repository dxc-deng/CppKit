#include "TestHarness.h"

#include <cppkit/coro/FrameAllocator.h>
#include <cppkit/coro/Generator.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <atomic>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace cppkit::coro;

namespace {

std::atomic<int> g_allocations{0};
std::atomic<int> g_deallocations{0};

void* test_allocate(std::size_t size) {
  g_allocations.fetch_add(1, std::memory_order_relaxed);
  return ::operator new(size);
}

void test_deallocate(void* pointer, std::size_t size) {
  (void)size;
  g_deallocations.fetch_add(1, std::memory_order_relaxed);
  ::operator delete(pointer);
}

Generator<int> numbers(int count) {
  for (int i = 0; i < count; ++i) {
    co_yield i;
  }
}

Generator<std::unique_ptr<int>> unique_numbers() {
  co_yield std::make_unique<int>(7);
  co_yield std::make_unique<int>(8);
}

Generator<int> failing_generator() {
  co_yield 1;
  throw std::runtime_error("generator boom");
}

Task<int> answer_task() { co_return 42; }

}  // namespace

TEST(CoroGenerator, YieldsValues) {
  std::vector<int> values;
  for (int value : numbers(4)) {
    values.push_back(value);
  }
  EXPECT_EQ(values.size(), std::size_t{4});
  EXPECT_EQ(values[0], 0);
  EXPECT_EQ(values[3], 3);
}

TEST(CoroGenerator, MoveOnlyValues) {
  std::vector<int> values;
  for (auto& value : unique_numbers()) {
    values.push_back(*value);
  }
  EXPECT_EQ(values.size(), std::size_t{2});
  EXPECT_EQ(values[0], 7);
  EXPECT_EQ(values[1], 8);
}

TEST(CoroGenerator, PropagatesException) {
  auto generator = failing_generator();
  auto it = generator.begin();
  EXPECT_TRUE(it != generator.end());
  EXPECT_EQ(*it, 1);

  bool threw = false;
  try {
    ++it;
  } catch (const std::runtime_error& error) {
    threw = true;
    EXPECT_EQ(std::string(error.what()), std::string("generator boom"));
  }
  EXPECT_TRUE(threw);
}

TEST(CoroGenerator, FrameAllocatorIsUsed) {
  g_allocations.store(0);
  g_deallocations.store(0);
  set_frame_allocator(FrameAllocator{test_allocate, test_deallocate});

  {
    ThreadPoolRuntime runtime(1);
    EXPECT_EQ(sync_wait(runtime, answer_task()), 42);

    int total = 0;
    for (int value : numbers(3)) {
      total += value;
    }
    EXPECT_EQ(total, 3);
  }

  set_frame_allocator(FrameAllocator{});
  EXPECT_TRUE(g_allocations.load() > 0);
  EXPECT_EQ(g_allocations.load(), g_deallocations.load());
}
