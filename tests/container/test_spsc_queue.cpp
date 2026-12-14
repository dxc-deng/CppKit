#include "TestHarness.h"

#include <cppkit/container/SpscQueue.h>

#include <memory>
#include <thread>

using cppkit::container::SpscQueue;

TEST(SpscQueue, CapacityRoundUpAndFifo) {
  SpscQueue<int> queue(3);
  EXPECT_EQ(queue.capacity(), std::size_t{4});
  EXPECT_TRUE(queue.empty());

  for (int i = 0; i < 4; ++i) {
    EXPECT_TRUE(queue.try_push(i));
  }
  EXPECT_FALSE(queue.try_push(4));

  for (int i = 0; i < 4; ++i) {
    int value = -1;
    EXPECT_TRUE(queue.try_pop(value));
    EXPECT_EQ(value, i);
  }
  EXPECT_TRUE(queue.empty());
}

TEST(SpscQueue, WrapAndMoveOnlyValues) {
  SpscQueue<int> queue(2);
  queue.try_push(1);
  queue.try_push(2);
  int value = 0;
  EXPECT_TRUE(queue.try_pop(value));
  EXPECT_EQ(value, 1);
  EXPECT_TRUE(queue.try_push(3));
  EXPECT_TRUE(queue.try_pop(value));
  EXPECT_EQ(value, 2);
  EXPECT_TRUE(queue.try_pop(value));
  EXPECT_EQ(value, 3);

  SpscQueue<std::unique_ptr<int>> objects(2);
  EXPECT_TRUE(objects.try_emplace(std::make_unique<int>(9)));
  std::unique_ptr<int> object;
  EXPECT_TRUE(objects.try_pop(object));
  EXPECT_EQ(*object, 9);
}

TEST(SpscQueue, SingleProducerSingleConsumerStress) {
  constexpr int kCount = 50000;
  SpscQueue<int> queue(1024);

  std::thread producer([&] {
    for (int i = 0; i < kCount; ++i) {
      while (!queue.try_push(i)) {
        std::this_thread::yield();
      }
    }
  });

  long long sum = 0;
  for (int i = 0; i < kCount; ++i) {
    int value = 0;
    while (!queue.try_pop(value)) {
      std::this_thread::yield();
    }
    sum += value;
  }

  producer.join();
  EXPECT_EQ(sum, static_cast<long long>(kCount) * (kCount - 1) / 2);
  EXPECT_TRUE(queue.empty());
}
