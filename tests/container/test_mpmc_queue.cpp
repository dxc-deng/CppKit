#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/container/MpmcQueue.h>

#include <atomic>
#include <chrono>
#include <future>
#include <optional>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using cppkit::container::MpmcQueue;

namespace {

int pop_int(MpmcQueue<int>& queue) {
  auto value = queue.try_pop();
  EXPECT_TRUE(value.has_value());
  return value.value_or(-1);
}

}  // namespace

TEST(MpmcQueue, TryPushPopAndOverflow) {
  MpmcQueue<int> queue(2);
  EXPECT_TRUE(queue.try_push(1).has_value());
  EXPECT_TRUE(queue.try_push(2).has_value());

  auto overflow = queue.try_push(3);
  EXPECT_FALSE(overflow.has_value());
  EXPECT_EQ(overflow.error().code(), cppkit::make_error_code(cppkit::errc::k_overflow));

  EXPECT_EQ(pop_int(queue), 1);
  EXPECT_EQ(pop_int(queue), 2);
  EXPECT_FALSE(queue.try_pop().has_value());
}

TEST(MpmcQueue, BlockingPushAndCloseWakeup) {
  MpmcQueue<int> queue(1);
  EXPECT_TRUE(queue.push(1).has_value());

  std::promise<cppkit::Status> pushed;
  auto pushed_future = pushed.get_future();
  std::thread producer([&] { pushed.set_value(queue.push(2)); });

  std::this_thread::sleep_for(20ms);
  EXPECT_EQ(pop_int(queue), 1);
  producer.join();
  EXPECT_TRUE(pushed_future.get().has_value());
  EXPECT_EQ(pop_int(queue), 2);

  std::promise<std::optional<int>> popped;
  auto popped_future = popped.get_future();
  std::thread consumer([&] { popped.set_value(queue.pop()); });
  std::this_thread::sleep_for(20ms);
  queue.close();
  consumer.join();

  auto result = popped_future.get();
  EXPECT_FALSE(result.has_value());
  EXPECT_TRUE(queue.closed());
  auto closed = queue.try_push(3);
  EXPECT_FALSE(closed.has_value());
  EXPECT_EQ(closed.error().code(), cppkit::make_error_code(cppkit::errc::k_shutdown));
}

TEST(MpmcQueue, MultiProducerMultiConsumerStress) {
  constexpr int kProducers = 4;
  constexpr int kConsumers = 4;
  constexpr int kPerProducer = 5000;

  MpmcQueue<int> queue(64);
  std::vector<std::thread> producers;
  for (int producer = 0; producer < kProducers; ++producer) {
    producers.emplace_back([&, producer] {
      for (int i = 0; i < kPerProducer; ++i) {
        (void)queue.push(producer * kPerProducer + i);
      }
    });
  }

  std::atomic<long long> sum{0};
  std::vector<std::thread> consumers;
  for (int consumer = 0; consumer < kConsumers; ++consumer) {
    consumers.emplace_back([&] {
      long long local = 0;
      while (auto value = queue.pop()) {
        local += *value;
      }
      sum.fetch_add(local, std::memory_order_relaxed);
    });
  }

  for (auto& producer : producers) {
    producer.join();
  }
  queue.close();
  for (auto& consumer : consumers) {
    consumer.join();
  }

  const long long total = static_cast<long long>(kProducers) * kPerProducer;
  EXPECT_EQ(sum.load(), total * (total - 1) / 2);
}
