#include "ContainerTestTypes.h"
#include "TestHarness.h"

#include <cppkit/container/SmallFlatMap.h>

#include <algorithm>
#include <string>
#include <vector>

using cppkit::container::SmallFlatMap;
using cppkit::container::SmallFlatSet;
using cppkit::test::MoveOnly;

TEST(SmallFlatMap, InsertFindUpdateAndSpill) {
  SmallFlatMap<int, std::string, 3> map;
  for (int i = 0; i < 6; ++i) {
    EXPECT_TRUE(map.try_emplace(i, "value" + std::to_string(i)).second);
  }
  EXPECT_EQ(map.size(), std::size_t{6});
  EXPECT_FALSE(map.is_inline());
  EXPECT_TRUE(map.contains(4));
  EXPECT_EQ(map.find(4)->second, std::string("value4"));

  EXPECT_FALSE(map.try_emplace(4, "other").second);
  EXPECT_EQ(map.find(4)->second, std::string("value4"));

  map.insert_or_assign(4, "updated");
  EXPECT_EQ(map.find(4)->second, std::string("updated"));
  map[7] = "seven";
  EXPECT_EQ(map.find(7)->second, std::string("seven"));

  std::vector<int> keys;
  for (const auto& entry : map) {
    keys.push_back(entry.first);
  }
  EXPECT_TRUE(std::is_sorted(keys.begin(), keys.end()));

  EXPECT_EQ(map.erase(4), std::size_t{1});
  EXPECT_FALSE(map.contains(4));
  map.clear();
  EXPECT_TRUE(map.empty());
}

TEST(SmallFlatMap, MoveOnlyValuesAndSet) {
  SmallFlatMap<int, MoveOnly, 2> map;
  map.try_emplace(1, 10);
  map.try_emplace(2, 20);
  EXPECT_EQ(map.find(1)->second.value, 10);

  SmallFlatSet<int, 2> set;
  EXPECT_TRUE(set.insert(3).second);
  EXPECT_TRUE(set.insert(1).second);
  EXPECT_FALSE(set.insert(3).second);
  EXPECT_TRUE(set.contains(1));
  EXPECT_FALSE(set.contains(2));
  EXPECT_EQ(set.erase(3), std::size_t{1});
  EXPECT_EQ(set.size(), std::size_t{1});
}
