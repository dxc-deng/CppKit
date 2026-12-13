#include "TestHarness.h"

#include <cppkit/coro/Combinators.h>
#include <cppkit/coro/Scope.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <atomic>
#include <chrono>
#include <coroutine>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using namespace cppkit::coro;

namespace {

Task<void> delay_task(Runtime& runtime, std::chrono::milliseconds delay) {
  co_await sleep_for(runtime, delay);
}

Task<void> delay_and_mark(Runtime& runtime, std::chrono::milliseconds delay,
                          std::atomic<bool>& finished) {
  co_await sleep_for(runtime, delay);
  finished.store(true);
}

Task<int> delayed_value(Runtime& runtime, int value, std::chrono::milliseconds delay) {
  co_await sleep_for(runtime, delay);
  co_return value;
}

Task<std::string> delayed_string(Runtime& runtime, std::string value,
                                 std::chrono::milliseconds delay) {
  co_await sleep_for(runtime, delay);
  co_return value;
}

Task<void> increment_after(Runtime& runtime, std::atomic<int>& count,
                           std::chrono::milliseconds delay) {
  co_await sleep_for(runtime, delay);
  count.fetch_add(1, std::memory_order_relaxed);
}

Task<void> failing_task() {
  co_await std::suspend_never{};
  throw std::runtime_error("boom");
}

Task<std::size_t> when_any_case(Runtime& runtime) {
  std::vector<Task<void>> tasks;
  tasks.push_back(delay_task(runtime, 50ms));
  tasks.push_back(delay_task(runtime, 5ms));
  co_return co_await when_any(runtime, std::move(tasks));
}

Task<std::size_t> race_case(Runtime& runtime, std::atomic<bool>& slow_finished) {
  std::vector<Task<void>> tasks;
  tasks.push_back(delay_and_mark(runtime, 100ms, slow_finished));
  tasks.push_back(delay_task(runtime, 5ms));
  co_return co_await race(runtime, std::move(tasks));
}

Task<void> when_all_case(Runtime& runtime, std::atomic<int>& count) {
  co_await when_all(runtime,
                    increment_after(runtime, count, 1ms),
                    increment_after(runtime, count, 1ms),
                    increment_after(runtime, count, 1ms));
}

Task<void> scope_cancel_case(Runtime& runtime, std::atomic<bool>& child_finished) {
  Scope scope(runtime);
  scope.spawn(delay_and_mark(runtime, 100ms, child_finished));
  scope.cancel();
  co_await scope.join();
}

Task<void> scope_error_case(Runtime& runtime, std::atomic<bool>& sibling_finished,
                            std::promise<std::string>& error) {
  // Keep the Scope (and its stored exception_ptr) alive while reading the
  // rethrown exception. Destroying it first can release the exception object
  // before the catch handler observes it.
  Scope scope(runtime);
  scope.spawn(delay_and_mark(runtime, 100ms, sibling_finished));
  scope.spawn(failing_task());
  try {
    co_await scope.join();
  } catch (const std::runtime_error& ex) {
    error.set_value(ex.what());
  }
}

Task<void> parent_cancel_case(Runtime& runtime, std::atomic<bool>& child_finished) {
  Scope scope(runtime);
  scope.spawn(delay_and_mark(runtime, 100ms, child_finished));
  co_await scope.join();
}

Task<void> lvalue_source(Runtime& runtime, int& value) {
  co_await sleep_for(runtime, 1ms);
  value = 42;
}

Task<void> lvalue_await_case(Runtime& runtime, int& value) {
  auto task = lvalue_source(runtime, value);
  co_await task;
}

Task<void> handle_await_case(Runtime& runtime, int& value) {
  auto handle = spawn(runtime, delayed_value(runtime, 42, 5ms));
  value = co_await handle;
}

Task<std::tuple<int, std::string>> typed_when_all_case(Runtime& runtime) {
  co_return co_await when_all(runtime, delayed_value(runtime, 7, 5ms),
                              delayed_string(runtime, "seven", 1ms));
}

}  // namespace

TEST(CoroCombinators, WhenAnyReturnsFirstIndex) {
  ThreadPoolRuntime runtime(2);
  const std::size_t index = sync_wait(runtime, when_any_case(runtime));
  EXPECT_EQ(index, std::size_t{1});
}

TEST(CoroCombinators, RaceCancelsLosers) {
  ThreadPoolRuntime runtime(2);
  std::atomic<bool> slow_finished{false};

  const std::size_t index = sync_wait(runtime, race_case(runtime, slow_finished));
  EXPECT_EQ(index, std::size_t{1});

  std::this_thread::sleep_for(150ms);
  EXPECT_FALSE(slow_finished.load());
}

TEST(CoroCombinators, VariadicWhenAll) {
  ThreadPoolRuntime runtime(3);
  std::atomic<int> count{0};

  sync_wait(runtime, when_all_case(runtime, count));
  EXPECT_EQ(count.load(), 3);
}

TEST(CoroCombinators, WithTimeoutReturnsValue) {
  ThreadPoolRuntime runtime(2);
  auto value = sync_wait(runtime, with_timeout(runtime, delayed_value(runtime, 42, 5ms), 100ms));
  EXPECT_TRUE(value.has_value());
  if (value) {
    EXPECT_EQ(*value, 42);
  }
}

TEST(CoroCombinators, WithTimeoutExpires) {
  ThreadPoolRuntime runtime(2);
  auto value = sync_wait(runtime, with_timeout(runtime, delayed_value(runtime, 42, 100ms), 5ms));
  EXPECT_FALSE(value.has_value());
}

TEST(CoroCombinators, WithTimeoutVoidOverload) {
  ThreadPoolRuntime runtime(2);
  EXPECT_TRUE(sync_wait(runtime, with_timeout(runtime, delay_task(runtime, 5ms), 100ms)));
  EXPECT_FALSE(sync_wait(runtime, with_timeout(runtime, delay_task(runtime, 100ms), 5ms)));
}

TEST(CoroCombinators, ScopeCancelStopsChildren) {
  ThreadPoolRuntime runtime(2);
  std::atomic<bool> child_finished{false};

  sync_wait(runtime, scope_cancel_case(runtime, child_finished));
  EXPECT_FALSE(child_finished.load());
}

TEST(CoroCombinators, ScopeFailureCancelsSiblings) {
  ThreadPoolRuntime runtime(2);
  std::atomic<bool> sibling_finished{false};
  std::promise<std::string> error;
  auto error_future = error.get_future();

  sync_wait(runtime, scope_error_case(runtime, sibling_finished, error));

  if (error_future.wait_for(1s) != std::future_status::ready) {
    throw std::runtime_error("timeout waiting for scope error");
  }
  EXPECT_EQ(error_future.get(), std::string("boom"));
  EXPECT_FALSE(sibling_finished.load());
}

TEST(CoroCombinators, ScopeInheritsParentCancellation) {
  ThreadPoolRuntime runtime(2);
  std::atomic<bool> child_finished{false};

  auto handle = spawn(runtime, parent_cancel_case(runtime, child_finished));
  handle.cancel();
  handle.join();

  EXPECT_FALSE(child_finished.load());
}

TEST(CoroCombinators, LvalueTaskCanBeAwaited) {
  ThreadPoolRuntime runtime(2);
  int value = 0;

  sync_wait(runtime, lvalue_await_case(runtime, value));
  EXPECT_EQ(value, 42);
}

TEST(CoroCombinators, TaskHandleCanBeAwaited) {
  ThreadPoolRuntime runtime(2);
  int value = 0;

  sync_wait(runtime, handle_await_case(runtime, value));
  EXPECT_EQ(value, 42);
}

TEST(CoroCombinators, WhenAllAggregatesValues) {
  ThreadPoolRuntime runtime(2);

  auto result = sync_wait(runtime, typed_when_all_case(runtime));
  EXPECT_EQ(std::get<0>(result), 7);
  EXPECT_EQ(std::get<1>(result), std::string("seven"));
}
