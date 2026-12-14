#include "TestHarness.h"

#include <cppkit/coro/Channel.h>
#include <cppkit/coro/Select.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

using namespace cppkit::coro;
using namespace std::chrono_literals;

namespace {

Task<void> select_two(Channel<int>& first, Channel<int>& second, std::size_t& index,
                      int& value) {
  auto result = co_await select(first, second);
  index = result.index;
  value = result.value;
  co_return;
}

Task<void> wait_and_catch(Channel<int>& first, Channel<int>& second, bool& cancelled) {
  try {
    (void)co_await select(first, second);
  } catch (const TaskCancelled&) {
    cancelled = true;
  }
  co_return;
}

Task<void> select_unique(Channel<std::unique_ptr<int>>& channel,
                         std::unique_ptr<int>& value) {
  auto result = co_await select(channel);
  value = std::move(result.value);
  co_return;
}

Task<void> select_closed(Channel<int>& first, Channel<int>& second, bool& threw,
                         std::string& message) {
  try {
    std::size_t index = 0;
    int value = 0;
    auto result = co_await select(first, second);
    index = result.index;
    value = result.value;
    (void)index;
    (void)value;
  } catch (const ChannelClosed& error) {
    threw = true;
    message = error.what();
  }
  co_return;
}

}  // namespace

TEST(CoroSelect, SelectsReadyChannel) {
  ThreadPoolRuntime runtime(1);
  Channel<int> first(runtime);
  Channel<int> second(runtime);

  EXPECT_TRUE(second.try_send(42));

  std::size_t index = 99;
  int value = 0;
  sync_wait(runtime, select_two(first, second, index, value));
  EXPECT_EQ(index, std::size_t{1});
  EXPECT_EQ(value, 42);
}

TEST(CoroSelect, PreservesValuesWhenBothReady) {
  ThreadPoolRuntime runtime(1);
  Channel<int> first(runtime);
  Channel<int> second(runtime);

  EXPECT_TRUE(first.try_send(1));
  EXPECT_TRUE(second.try_send(2));

  std::size_t first_index = 99;
  int first_value = 0;
  sync_wait(runtime, select_two(first, second, first_index, first_value));
  EXPECT_EQ(first_index, std::size_t{0});
  EXPECT_EQ(first_value, 1);

  std::size_t second_index = 99;
  int second_value = 0;
  sync_wait(runtime, select_two(first, second, second_index, second_value));
  EXPECT_EQ(second_index, std::size_t{1});
  EXPECT_EQ(second_value, 2);
}

TEST(CoroSelect, WakesWhenSenderArrives) {
  ThreadPoolRuntime runtime(2);
  Channel<int> first(runtime);
  Channel<int> second(runtime);

  std::size_t index = 99;
  int value = 0;
  auto handle = spawn(runtime, select_two(first, second, index, value));

  std::this_thread::sleep_for(10ms);
  EXPECT_TRUE(second.try_send(7));
  handle.join();

  EXPECT_EQ(index, std::size_t{1});
  EXPECT_EQ(value, 7);
}

TEST(CoroSelect, ClosedChannelThrows) {
  ThreadPoolRuntime runtime(1);
  Channel<int> first(runtime);
  Channel<int> second(runtime);
  first.close();

  bool threw = false;
  std::string message;
  sync_wait(runtime, select_closed(first, second, threw, message));
  EXPECT_TRUE(threw);
  EXPECT_EQ(message, std::string("operation on a closed object: channel is closed"));
}

TEST(CoroSelect, CancellationStopsWaiter) {
  ThreadPoolRuntime runtime(1);
  Channel<int> first(runtime);
  Channel<int> second(runtime);
  bool cancelled = false;

  auto handle = spawn(runtime, wait_and_catch(first, second, cancelled));
  std::this_thread::sleep_for(5ms);
  handle.cancel();
  handle.join();
  EXPECT_TRUE(cancelled);
}

TEST(CoroSelect, MoveOnlyValues) {
  ThreadPoolRuntime runtime(1);
  Channel<std::unique_ptr<int>> channel(runtime);
  EXPECT_TRUE(channel.try_send(std::make_unique<int>(9)));

  std::unique_ptr<int> value;
  sync_wait(runtime, select_unique(channel, value));
  EXPECT_TRUE(value != nullptr);
  EXPECT_EQ(*value, 9);
}
