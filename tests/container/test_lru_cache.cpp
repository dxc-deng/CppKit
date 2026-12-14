#include "TestHarness.h"

#include <cppkit/container/LruCache.h>

#include <memory>
#include <string>

using cppkit::container::LruCache;

TEST(LruCache, RecencyAndEviction) {
  LruCache<int, std::string> cache(2);
  cache.put(1, "one");
  cache.put(2, "two");

  EXPECT_EQ(*cache.get(1), std::string("one"));
  cache.put(3, "three");

  EXPECT_TRUE(cache.contains(1));
  EXPECT_FALSE(cache.contains(2));
  EXPECT_TRUE(cache.contains(3));
  EXPECT_EQ(cache.size(), std::size_t{2});

  cache.put(1, "updated");
  EXPECT_EQ(*cache.peek(1), std::string("updated"));
  EXPECT_EQ(cache.size(), std::size_t{2});
}

TEST(LruCache, EraseClearAndMoveOnlyValues) {
  LruCache<int, std::unique_ptr<int>> cache(2);
  cache.put(1, std::make_unique<int>(10));
  cache.put(2, std::make_unique<int>(20));
  EXPECT_EQ(**cache.get(1), 10);

  EXPECT_TRUE(cache.erase(1));
  EXPECT_FALSE(cache.contains(1));
  EXPECT_FALSE(cache.erase(1));

  cache.clear();
  EXPECT_TRUE(cache.empty());

  LruCache<int, int> zero_capacity(0);
  zero_capacity.put(1, 1);
  EXPECT_TRUE(zero_capacity.empty());
  EXPECT_TRUE(zero_capacity.get(1) == nullptr);
}
