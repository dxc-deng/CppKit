#include "TestHarness.h"

#include <cppkit/coro/AsyncMutex.h>
#include <cppkit/coro/Channel.h>
#include <cppkit/coro/Runtime.h>
#include <cppkit/coro/Scope.h>
#include <cppkit/coro/Semaphore.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std::chrono_literals;
using namespace cppkit::coro;

namespace {

template <typename T>
T await_future(std::future<T>& future, const char* what,
              std::chrono::milliseconds timeout = 5s) {
  if (future.wait_for(timeout) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  return future.get();
}

void await_void(std::future<void>& future, const char* what,
               std::chrono::milliseconds timeout = 5s) {
  if (future.wait_for(timeout) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  future.get();
}

Task<void> value_task(Runtime& runtime, std::atomic<int>& result, std::promise<void>& done) {
  co_await sleep_for(runtime, 5ms);
  result.store(42);
  done.set_value();
}

Task<std::unique_ptr<int>> make_unique_value() {
  co_return std::make_unique<int>(7);
}

Task<void> move_only_task(Runtime& runtime, std::atomic<int>& result, std::promise<void>& done) {
  (void)runtime;
  auto value = co_await make_unique_value();
  result.store(*value);
  done.set_value();
}

Task<void> mutex_worker(AsyncMutex& mutex, int& counter, int iterations,
                       std::promise<void>& done) {
  for (int i = 0; i < iterations; ++i) {
    co_await mutex.lock();
    ++counter;
    mutex.unlock();
  }
  done.set_value();
}

Task<void> semaphore_worker(Semaphore& semaphore, int& counter, int iterations,
                           std::promise<void>& done) {
  for (int i = 0; i < iterations; ++i) {
    co_await semaphore.acquire();
    ++counter;
    semaphore.release();
  }
  done.set_value();
}

Task<void> producer(Channel<int>& channel, int count, std::promise<void>& done) {
  for (int i = 0; i < count; ++i) {
    co_await channel.send(i);
  }
  channel.close();
  done.set_value();
}

Task<void> consumer(Channel<int>& channel, std::atomic<int>& sum,
                    std::promise<void>& done) {
  try {
    while (true) {
      sum.fetch_add(co_await channel.receive());
    }
  } catch (const ChannelClosed&) {
  }
  done.set_value();
}

Task<void> counted_worker(std::atomic<int>& counter, int iterations, std::promise<void>& done) {
  for (int i = 0; i < iterations; ++i) {
    counter.fetch_add(1, std::memory_order_relaxed);
  }
  done.set_value();
  co_return;
}

Task<void> fail_task() {
  throw std::runtime_error("scope boom");
  co_return;
}

Task<void> scope_fail_task(Runtime& runtime, std::promise<std::string>& error) {
  Scope scope(runtime);
  scope.spawn(fail_task());
  try {
    co_await scope.join();
  } catch (const std::exception& ex) {
    error.set_value(ex.what());
  }
}

}  // namespace

TEST(CoroCore, TaskValueAndSleep) {
  ThreadPoolRuntime runtime(2);
  std::atomic<int> result{0};
  std::promise<void> done;
  auto done_future = done.get_future();

  spawn(runtime, value_task(runtime, result, done));
  await_void(done_future, "value task");

  EXPECT_EQ(result.load(), 42);
}

TEST(CoroCore, MoveOnlyValue) {
  ThreadPoolRuntime runtime(2);
  std::atomic<int> result{0};
  std::promise<void> done;
  auto done_future = done.get_future();

  spawn(runtime, move_only_task(runtime, result, done));
  await_void(done_future, "move-only task");

  EXPECT_EQ(result.load(), 7);
}

TEST(CoroCore, AsyncMutex) {
  ThreadPoolRuntime runtime(2);
  AsyncMutex mutex(runtime);
  int counter = 0;

  std::promise<void> first_done;
  std::promise<void> second_done;
  auto first_future = first_done.get_future();
  auto second_future = second_done.get_future();

  spawn(runtime, mutex_worker(mutex, counter, 100, first_done));
  spawn(runtime, mutex_worker(mutex, counter, 100, second_done));

  await_void(first_future, "first mutex worker");
  await_void(second_future, "second mutex worker");
  EXPECT_EQ(counter, 200);
}

TEST(CoroCore, Semaphore) {
  ThreadPoolRuntime runtime(2);
  Semaphore semaphore(runtime, 1);
  int counter = 0;

  std::promise<void> first_done;
  std::promise<void> second_done;
  auto first_future = first_done.get_future();
  auto second_future = second_done.get_future();

  spawn(runtime, semaphore_worker(semaphore, counter, 100, first_done));
  spawn(runtime, semaphore_worker(semaphore, counter, 100, second_done));

  await_void(first_future, "first semaphore worker");
  await_void(second_future, "second semaphore worker");
  EXPECT_EQ(counter, 200);
}

TEST(CoroCore, Channel) {
  ThreadPoolRuntime runtime(2);
  Channel<int> channel(runtime, 4);
  std::atomic<int> sum{0};

  std::promise<void> producer_done;
  std::promise<void> consumer_done;
  auto producer_future = producer_done.get_future();
  auto consumer_future = consumer_done.get_future();

  spawn(runtime, producer(channel, 100, producer_done));
  spawn(runtime, consumer(channel, sum, consumer_done));

  await_void(producer_future, "producer");
  await_void(consumer_future, "consumer");
  EXPECT_EQ(sum.load(), 4950);
}

TEST(CoroCore, WhenAll) {
  ThreadPoolRuntime runtime(4);
  std::atomic<int> counter{0};
  std::promise<void> done;
  auto done_future = done.get_future();

  spawn(runtime, [](Runtime& rt, std::atomic<int>& value,
                    std::promise<void>& promise) -> Task<void> {
    std::vector<Task<void>> tasks;
    std::promise<void> unused[4];
    for (int i = 0; i < 4; ++i) {
      tasks.push_back(counted_worker(value, 50, unused[i]));
    }
    co_await when_all(rt, std::move(tasks));
    promise.set_value();
  }(runtime, counter, done));

  await_void(done_future, "when_all");
  EXPECT_EQ(counter.load(), 200);
}

TEST(CoroCore, ScopePropagatesException) {
  ThreadPoolRuntime runtime(2);
  std::promise<std::string> error;
  auto error_future = error.get_future();

  spawn(runtime, scope_fail_task(runtime, error));
  const std::string message = await_future(error_future, "scope error");
  EXPECT_EQ(message, std::string("scope boom"));
}