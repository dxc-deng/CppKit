#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/coro/Channel.h>
#include <cppkit/coro/Sleep.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace cppkit;
using namespace cppkit::coro;
using namespace std::chrono_literals;

namespace {

Task<void> random_worker(Runtime& runtime, Channel<int>& channel, std::uint32_t seed,
                         std::atomic<int>& completed, std::atomic<int>& cancelled) {
  try {
    for (int step = 0; step < 4; ++step) {
      switch ((seed >> (step * 2U)) & 3U) {
        case 0:
          co_await sleep_for(runtime, 1ms);
          break;
        case 1: {
          auto ready = channel.try_receive();
          if (!ready || !*ready) {
            (void)co_await channel.receive();
          }
          break;
        }
        case 2: {
          const Status sent = channel.try_send(step);
          if (!sent) {
            (void)co_await channel.send(step);
          }
          break;
        }
        default:
          co_await sleep_for(runtime, 2ms);
          break;
      }
    }
    completed.fetch_add(1, std::memory_order_relaxed);
  } catch (const TaskCancelled&) {
    cancelled.fetch_add(1, std::memory_order_relaxed);
    throw;
  }
}

}  // namespace

TEST(CoroCancel, RandomizedCancellationStorm) {
  ThreadPoolRuntime runtime(4);
  std::mt19937 rng(0xC0FFEEU);

  for (int iteration = 0; iteration < 60; ++iteration) {
    Channel<int> channel(runtime, 4);
    std::atomic<int> completed{0};
    std::atomic<int> cancelled{0};

    std::vector<TaskHandle<void>> handles;
    handles.reserve(8);
    for (int worker = 0; worker < 8; ++worker) {
      handles.push_back(
          spawn(runtime, random_worker(runtime, channel, static_cast<std::uint32_t>(rng()),
                                       completed, cancelled)));
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(rng() % 3U));
    for (auto& handle : handles) {
      handle.cancel();
    }

    int joined_cancelled = 0;
    for (auto& handle : handles) {
      if (handle.future().wait_for(5s) != std::future_status::ready) {
        throw std::runtime_error("random cancellation worker did not settle");
      }
      auto result = handle.join_result();
      if (!result) {
        EXPECT_EQ(result.error().code(), make_error_code(errc::k_cancelled));
        ++joined_cancelled;
      }
    }

    EXPECT_EQ(completed.load() + cancelled.load(), 8);
    EXPECT_EQ(joined_cancelled, cancelled.load());
  }
}
