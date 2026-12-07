#include "TestHarness.h"

#include <cppkit/coro/AsyncMutex.h>
#include <cppkit/coro/Channel.h>
#include <cppkit/coro/Semaphore.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <atomic>
#include <chrono>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace cppkit::coro;
using namespace std::chrono_literals;

namespace {

void await_ready(std::future<void>& future, const char* what) {
  if (future.wait_for(5s) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  future.get();
}

template <typename T>
void expect_cancelled(TaskHandle<T> handle, const char* what) {
  auto& future = handle.future();
  if (future.wait_for(5s) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  try {
    handle.join();
  } catch (const TaskCancelled&) {
    return;
  }
  throw std::runtime_error(std::string("expected TaskCancelled from ") + what);
}

Task<int> answer() { co_return 42; }

Task<void> cancellable_sleep(Runtime& runtime, std::promise<void>& started,
                             std::atomic<bool>& caught) {
  started.set_value();
  try {
    co_await sleep_for(runtime, 10s);
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

Task<void> nested_child(Runtime& runtime, std::promise<void>& started,
                        std::atomic<bool>& caught) {
  started.set_value();
  try {
    co_await sleep_for(runtime, 10s);
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

Task<void> nested_parent(Runtime& runtime, std::promise<void>& started,
                         std::atomic<bool>& caught) {
  co_await nested_child(runtime, started, caught);
}

Task<void> cancellable_receive(Channel<int>& channel, std::promise<void>& started,
                               std::atomic<bool>& caught) {
  started.set_value();
  try {
    (void)co_await channel.receive();
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

Task<void> cancellable_send(Channel<int>& channel, int value, std::promise<void>& started,
                            std::atomic<bool>& caught) {
  started.set_value();
  try {
    co_await channel.send(value);
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

Task<void> cancellable_lock(AsyncMutex& mutex, std::promise<void>& started,
                            std::atomic<bool>& caught) {
  started.set_value();
  try {
    co_await mutex.lock();
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

Task<void> cancellable_acquire(Semaphore& semaphore, std::promise<void>& started,
                               std::atomic<bool>& caught) {
  started.set_value();
  try {
    co_await semaphore.acquire();
  } catch (const TaskCancelled&) {
    caught.store(true);
    throw;
  }
}

Task<void> stress_receive(Channel<int>& channel, std::atomic<int>& caught) {
  try {
    (void)co_await channel.receive();
  } catch (const TaskCancelled&) {
    caught.fetch_add(1, std::memory_order_relaxed);
    throw;
  }
}

Task<void> wait_for_close(Channel<int>& channel, std::promise<void>& started,
                          std::atomic<bool>& closed) {
  started.set_value();
  try {
    (void)co_await channel.receive();
  } catch (const ChannelClosed&) {
    closed.store(true);
  }
}

}  // namespace

TEST(CoroCancel, SyncWaitReturnsValue) {
  ThreadPoolRuntime runtime(2);
  EXPECT_EQ(sync_wait(runtime, answer()), 42);
}

TEST(CoroCancel, TaskHandleCancelsSleep) {
  ThreadPoolRuntime runtime(2);
  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, cancellable_sleep(runtime, started, caught));
  await_ready(started_future, "sleep task start");
  handle.cancel();
  expect_cancelled(std::move(handle), "cancelled sleep");
  EXPECT_TRUE(caught.load());
}

TEST(CoroCancel, CancellationPropagatesToAwaitedTask) {
  ThreadPoolRuntime runtime(2);
  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, nested_parent(runtime, started, caught));
  await_ready(started_future, "nested task start");
  handle.cancel();
  expect_cancelled(std::move(handle), "nested cancellation");
  EXPECT_TRUE(caught.load());
}

TEST(CoroCancel, ChannelReceiveCancellationRemovesWaiter) {
  ThreadPoolRuntime runtime(2);
  Channel<int> channel(runtime);
  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, cancellable_receive(channel, started, caught));
  await_ready(started_future, "receive waiter start");
  handle.cancel();
  expect_cancelled(std::move(handle), "cancelled receive");
  EXPECT_TRUE(caught.load());

  sync_wait(runtime, channel.send(7));
  EXPECT_EQ(sync_wait(runtime, channel.receive()), 7);
}

TEST(CoroCancel, ChannelSendCancellationRemovesWaiter) {
  ThreadPoolRuntime runtime(2);
  Channel<int> channel(runtime, 1);
  sync_wait(runtime, channel.send(1));

  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, cancellable_send(channel, 2, started, caught));
  await_ready(started_future, "send waiter start");
  handle.cancel();
  expect_cancelled(std::move(handle), "cancelled send");
  EXPECT_TRUE(caught.load());

  EXPECT_EQ(sync_wait(runtime, channel.receive()), 1);
  sync_wait(runtime, channel.send(3));
  EXPECT_EQ(sync_wait(runtime, channel.receive()), 3);
}

TEST(CoroCancel, AsyncMutexCancellationReleasesWaiter) {
  ThreadPoolRuntime runtime(2);
  AsyncMutex mutex(runtime);
  sync_wait(runtime, mutex.lock());

  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, cancellable_lock(mutex, started, caught));
  await_ready(started_future, "mutex waiter start");
  handle.cancel();
  expect_cancelled(std::move(handle), "cancelled mutex lock");
  EXPECT_TRUE(caught.load());

  mutex.unlock();
  sync_wait(runtime, mutex.lock());
  mutex.unlock();
}

TEST(CoroCancel, SemaphoreCancellationReleasesWaiter) {
  ThreadPoolRuntime runtime(2);
  Semaphore semaphore(runtime, 0);

  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, cancellable_acquire(semaphore, started, caught));
  await_ready(started_future, "semaphore waiter start");
  handle.cancel();
  expect_cancelled(std::move(handle), "cancelled semaphore acquire");
  EXPECT_TRUE(caught.load());

  semaphore.release();
  sync_wait(runtime, semaphore.acquire());
  semaphore.release();
}

TEST(CoroCancel, RuntimeStopCancelsPendingWaiters) {
  ThreadPoolRuntime runtime(2);
  Channel<int> channel(runtime);
  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, cancellable_receive(channel, started, caught));
  await_ready(started_future, "receive waiter start");

  runtime.request_stop();
  expect_cancelled(std::move(handle), "runtime stop cancellation");
  EXPECT_TRUE(caught.load());
}

TEST(CoroCancel, RuntimeStopCancelsSleep) {
  ThreadPoolRuntime runtime(2);
  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> caught{false};

  auto handle = spawn(runtime, cancellable_sleep(runtime, started, caught));
  await_ready(started_future, "sleep task start");

  runtime.request_stop();
  expect_cancelled(std::move(handle), "runtime stop sleep cancellation");
  EXPECT_TRUE(caught.load());
}

TEST(CoroCancel, ConcurrentCancellationStress) {
  ThreadPoolRuntime runtime(4);
  Channel<int> channel(runtime);

  constexpr int kTasks = 32;
  std::atomic<int> caught{0};
  std::vector<TaskHandle<void>> handles;
  handles.reserve(kTasks);

  for (int i = 0; i < kTasks; ++i) {
    handles.push_back(spawn(runtime, stress_receive(channel, caught)));
  }

  std::this_thread::sleep_for(50ms);
  for (auto& handle : handles) {
    handle.cancel();
  }
  for (auto& handle : handles) {
    expect_cancelled(std::move(handle), "stress cancellation");
  }

  EXPECT_EQ(caught.load(), kTasks);

  sync_wait(runtime, channel.send(99));
  EXPECT_EQ(sync_wait(runtime, channel.receive()), 99);
}

TEST(CoroCancel, ChannelCloseWakesReceiver) {
  ThreadPoolRuntime runtime(2);
  Channel<int> channel(runtime);
  std::promise<void> started;
  auto started_future = started.get_future();
  std::atomic<bool> closed{false};

  auto handle = spawn(runtime, wait_for_close(channel, started, closed));

  await_ready(started_future, "close waiter start");
  channel.close();
  handle.join();
  EXPECT_TRUE(closed.load());
}
