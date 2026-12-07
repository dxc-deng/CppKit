#include "TestHarness.h"

#include <cppkit/coro/AsyncMutex.h>
#include <cppkit/coro/Channel.h>
#include <cppkit/coro/Semaphore.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <cstddef>
#include <memory>
#include <utility>

using namespace cppkit::coro;

TEST(CoroPrimitives, AsyncMutexTryLockAndGuard) {
  ThreadPoolRuntime runtime(1);
  AsyncMutex mutex(runtime);

  EXPECT_TRUE(mutex.try_lock());
  EXPECT_FALSE(mutex.try_lock());

  {
    AsyncLockGuard guard(mutex, std::adopt_lock);
    EXPECT_FALSE(mutex.try_lock());
    AsyncLockGuard moved(std::move(guard));
  }

  EXPECT_TRUE(mutex.try_lock());
  mutex.unlock();
}

TEST(CoroPrimitives, SemaphoreTryAcquireAndCounts) {
  ThreadPoolRuntime runtime(1);
  Semaphore semaphore(runtime, 2);

  EXPECT_EQ(semaphore.capacity(), std::ptrdiff_t{2});
  EXPECT_EQ(semaphore.count(), std::ptrdiff_t{2});

  EXPECT_TRUE(semaphore.try_acquire());
  EXPECT_EQ(semaphore.count(), std::ptrdiff_t{1});
  EXPECT_TRUE(semaphore.try_acquire());
  EXPECT_EQ(semaphore.count(), std::ptrdiff_t{0});
  EXPECT_FALSE(semaphore.try_acquire());

  semaphore.release();
  EXPECT_EQ(semaphore.count(), std::ptrdiff_t{1});
}

TEST(CoroPrimitives, BoundedChannelTryOperations) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime, 2);

  EXPECT_EQ(channel.capacity(), std::size_t{2});
  EXPECT_TRUE(channel.empty());
  EXPECT_EQ(channel.size(), std::size_t{0});

  EXPECT_TRUE(channel.try_send(1));
  EXPECT_TRUE(channel.try_send(2));
  EXPECT_FALSE(channel.try_send(3));
  EXPECT_EQ(channel.size(), std::size_t{2});

  auto first = channel.try_receive();
  EXPECT_TRUE(first.has_value());
  EXPECT_EQ(*first, 1);
  EXPECT_EQ(channel.size(), std::size_t{1});

  auto second = channel.try_receive();
  EXPECT_TRUE(second.has_value());
  EXPECT_EQ(*second, 2);
  EXPECT_FALSE(channel.try_receive().has_value());
}

TEST(CoroPrimitives, UnboundedChannelTryOperations) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime);

  EXPECT_EQ(channel.capacity(), std::size_t{0});
  for (int i = 0; i < 64; ++i) {
    EXPECT_TRUE(channel.try_send(i));
  }
  EXPECT_EQ(channel.size(), std::size_t{64});

  for (int i = 0; i < 64; ++i) {
    auto value = channel.try_receive();
    EXPECT_TRUE(value.has_value());
    EXPECT_EQ(*value, i);
  }
  EXPECT_TRUE(channel.empty());
}

TEST(CoroPrimitives, ClosedChannelTryOperationsThrow) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime, 1);
  channel.close();

  bool send_threw = false;
  try {
    (void)channel.try_send(1);
  } catch (const ChannelClosed&) {
    send_threw = true;
  }
  EXPECT_TRUE(send_threw);

  bool receive_threw = false;
  try {
    (void)channel.try_receive();
  } catch (const ChannelClosed&) {
    receive_threw = true;
  }
  EXPECT_TRUE(receive_threw);
}

TEST(CoroPrimitives, ChannelCloseReasonPropagates) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime, 1);
  channel.close(std::make_exception_ptr(std::runtime_error("custom close")));

  bool threw = false;
  try {
    (void)channel.try_receive();
  } catch (const std::runtime_error& ex) {
    threw = true;
    EXPECT_EQ(std::string(ex.what()), std::string("custom close"));
  }
  EXPECT_TRUE(threw);
}

TEST(CoroPrimitives, MoveOnlyChannelTryOperations) {
  ThreadPoolRuntime runtime(1);
  Channel<std::unique_ptr<int>> channel(runtime, 1);

  EXPECT_TRUE(channel.try_send(std::make_unique<int>(7)));
  EXPECT_FALSE(channel.try_send(std::make_unique<int>(8)));

  auto value = channel.try_receive();
  EXPECT_TRUE(value.has_value());
  EXPECT_TRUE(value->get() != nullptr);
  EXPECT_EQ(**value, 7);
}
