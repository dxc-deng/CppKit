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
  EXPECT_TRUE(first->has_value());
  EXPECT_EQ(**first, 1);
  EXPECT_EQ(channel.size(), std::size_t{1});

  auto second = channel.try_receive();
  EXPECT_TRUE(second.has_value());
  EXPECT_TRUE(second->has_value());
  EXPECT_EQ(**second, 2);

  auto empty = channel.try_receive();
  EXPECT_TRUE(empty.has_value());
  EXPECT_FALSE(empty->has_value());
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
    EXPECT_TRUE(value->has_value());
    EXPECT_EQ(**value, i);
  }
  EXPECT_TRUE(channel.empty());
}

TEST(CoroPrimitives, ClosedChannelTryOperationsThrow) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime, 1);
  channel.close();

  auto send = channel.try_send(1);
  EXPECT_FALSE(send.has_value());
  EXPECT_EQ(send.error().code(), cppkit::make_error_code(cppkit::errc::k_closed));

  auto receive = channel.try_receive();
  EXPECT_FALSE(receive.has_value());
  EXPECT_EQ(receive.error().code(), cppkit::make_error_code(cppkit::errc::k_closed));
}

TEST(CoroPrimitives, ChannelCloseReasonPropagates) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime, 1);
  channel.close(cppkit::Error(cppkit::make_error_code(cppkit::errc::k_closed),
                             "custom close"));

  auto result = channel.try_receive();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), cppkit::make_error_code(cppkit::errc::k_closed));
  EXPECT_EQ(result.error().context(), std::string("custom close"));
}

TEST(CoroPrimitives, MoveOnlyChannelTryOperations) {
  ThreadPoolRuntime runtime(1);
  Channel<std::unique_ptr<int>> channel(runtime, 1);

  EXPECT_TRUE(channel.try_send(std::make_unique<int>(7)));
  EXPECT_FALSE(channel.try_send(std::make_unique<int>(8)));

  auto value = channel.try_receive();
  EXPECT_TRUE(value.has_value());
  EXPECT_TRUE(value->has_value());
  EXPECT_TRUE((*value)->get() != nullptr);
  EXPECT_EQ(***value, 7);
}
