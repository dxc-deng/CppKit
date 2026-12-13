#include "TestHarness.h"

#include <cppkit/coro/AsyncGenerator.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace cppkit::coro;
using namespace std::chrono_literals;

namespace {

AsyncGenerator<int> async_numbers(Runtime& runtime, int count) {
  for (int i = 0; i < count; ++i) {
    co_await sleep_for(runtime, 1ms);
    co_yield i;
  }
}

AsyncGenerator<std::unique_ptr<int>> async_unique_numbers() {
  co_yield std::make_unique<int>(7);
  co_yield std::make_unique<int>(8);
}

AsyncGenerator<int> async_failing(Runtime& runtime) {
  co_await sleep_for(runtime, 1ms);
  co_yield 1;
  throw std::runtime_error("async generator boom");
}

Task<void> collect_numbers(Runtime& runtime, std::vector<int>& values) {
  auto generator = async_numbers(runtime, 3);
  while (auto value = co_await generator.next()) {
    values.push_back(*value);
  }
  co_return;
}

Task<void> collect_unique(std::vector<int>& values) {
  auto generator = async_unique_numbers();
  while (auto value = co_await generator.next()) {
    values.push_back(**value);
  }
  co_return;
}

Task<void> collect_failure(Runtime& runtime, bool& threw, std::string& message) {
  auto generator = async_failing(runtime);
  try {
    while (auto value = co_await generator.next()) {
      (void)value;
    }
  } catch (const std::runtime_error& error) {
    threw = true;
    message = error.what();
  }
  co_return;
}

}  // namespace

TEST(CoroAsyncGenerator, YieldsAfterAwait) {
  ThreadPoolRuntime runtime(1);
  std::vector<int> values;
  sync_wait(runtime, collect_numbers(runtime, values));
  EXPECT_EQ(values.size(), std::size_t{3});
  EXPECT_EQ(values[0], 0);
  EXPECT_EQ(values[1], 1);
  EXPECT_EQ(values[2], 2);
}

TEST(CoroAsyncGenerator, MoveOnlyValues) {
  ThreadPoolRuntime runtime(1);
  std::vector<int> values;
  sync_wait(runtime, collect_unique(values));
  EXPECT_EQ(values.size(), std::size_t{2});
  EXPECT_EQ(values[0], 7);
  EXPECT_EQ(values[1], 8);
}

TEST(CoroAsyncGenerator, PropagatesException) {
  ThreadPoolRuntime runtime(1);
  bool threw = false;
  std::string message;
  sync_wait(runtime, collect_failure(runtime, threw, message));
  EXPECT_TRUE(threw);
  EXPECT_EQ(message, std::string("async generator boom"));
}
