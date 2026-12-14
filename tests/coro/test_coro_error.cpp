#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/coro/Channel.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <chrono>
#include <stdexcept>

using namespace cppkit;
using namespace cppkit::coro;
using namespace std::chrono_literals;

namespace {

Task<int> value_task() { co_return 7; }

Task<int> failing_task() {
  co_await std::suspend_never{};
  throw std::runtime_error("task boom");
}

Task<void> sleeping_task(Runtime& runtime) {
  co_await sleep_for(runtime, 10s);
}

Task<void> void_task() { co_return; }

}  // namespace

TEST(CoroError, JoinResultSuccessAndFailure) {
  ThreadPoolRuntime runtime(1);

  auto value = spawn(runtime, value_task()).join_result();
  EXPECT_TRUE(value.has_value());
  EXPECT_EQ(*value, 7);

  auto failure = spawn(runtime, failing_task()).join_result();
  EXPECT_FALSE(failure.has_value());
  EXPECT_EQ(failure.error().code(), make_error_code(errc::k_unknown));
  EXPECT_EQ(failure.error().context(), std::string("task boom"));

  auto void_result = spawn(runtime, void_task()).join_result();
  EXPECT_TRUE(void_result.has_value());
}

TEST(CoroError, JoinResultCancellation) {
  ThreadPoolRuntime runtime(1);
  auto handle = spawn(runtime, sleeping_task(runtime));
  handle.cancel();

  auto result = handle.join_result();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), make_error_code(errc::k_cancelled));
}

TEST(CoroError, ChannelTryResults) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime, 1);

  EXPECT_TRUE(channel.try_send(1).has_value());
  auto full = channel.try_send(2);
  EXPECT_FALSE(full.has_value());
  EXPECT_EQ(full.error().code(), make_error_code(errc::k_overflow));

  auto first = channel.try_receive();
  EXPECT_TRUE(first.has_value());
  EXPECT_TRUE(first->has_value());
  EXPECT_EQ(**first, 1);
  auto empty = channel.try_receive();
  EXPECT_TRUE(empty.has_value());
  EXPECT_FALSE(empty->has_value());
}

TEST(CoroError, ChannelCloseCarriesError) {
  ThreadPoolRuntime runtime(1);
  Channel<int> channel(runtime);
  channel.close(Error(make_error_code(errc::k_closed), "stop requested"));

  auto result = channel.try_receive();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), make_error_code(errc::k_closed));
  EXPECT_EQ(result.error().context(), std::string("stop requested"));

  auto send = channel.try_send(1);
  EXPECT_FALSE(send.has_value());
  EXPECT_EQ(send.error().code(), make_error_code(errc::k_closed));
}
