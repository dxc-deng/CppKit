#include "ContainerTestTypes.h"
#include "TestHarness.h"

#include <cppkit/container/SlotMap.h>

#include <memory>
#include <unordered_set>

using cppkit::container::SlotKey;
using cppkit::container::SlotMap;
using cppkit::test::MoveOnly;

TEST(SlotMap, InsertLookupEraseAndGeneration) {
  SlotMap<int> map;
  const SlotKey first = map.insert(10);
  const SlotKey second = map.insert(20);
  EXPECT_EQ(map.size(), std::size_t{2});
  EXPECT_TRUE(map.contains(first));
  EXPECT_EQ(*map.try_get(first), 10);
  EXPECT_EQ(*map.try_get(second), 20);

  EXPECT_TRUE(map.erase(first));
  EXPECT_FALSE(map.contains(first));
  EXPECT_TRUE(map.try_get(first) == nullptr);

  const SlotKey reused = map.insert(30);
  EXPECT_EQ(reused.index, first.index);
  EXPECT_TRUE(reused.generation != first.generation);
  EXPECT_FALSE(map.contains(first));
  EXPECT_EQ(*map.try_get(reused), 30);
}

TEST(SlotMap, IterationSkipsEmptySlots) {
  SlotMap<int> map;
  const SlotKey first = map.insert(1);
  const SlotKey second = map.insert(2);
  const SlotKey third = map.insert(3);
  map.erase(second);

  int sum = 0;
  for (int value : map) {
    sum += value;
  }
  EXPECT_EQ(sum, 4);
  EXPECT_TRUE(map.contains(first));
  EXPECT_TRUE(map.contains(third));
}

TEST(SlotMap, ClearInvalidatesKeysAndMoveOnlyValues) {
  SlotMap<std::unique_ptr<int>> map;
  SlotKey key = map.insert(std::make_unique<int>(7));
  EXPECT_EQ(**map.try_get(key), 7);
  map.clear();
  EXPECT_FALSE(map.contains(key));
  EXPECT_TRUE(map.empty());

  SlotMap<MoveOnly> objects;
  SlotKey object = objects.emplace(42);
  EXPECT_EQ(objects.try_get(object)->value, 42);
  EXPECT_TRUE(objects.erase(object));
}

TEST(SlotMap, HashSupportsUnorderedSet) {
  std::unordered_set<SlotKey> keys;
  SlotMap<int> map;
  keys.insert(map.insert(1));
  keys.insert(map.insert(2));
  EXPECT_EQ(keys.size(), std::size_t{2});
}
