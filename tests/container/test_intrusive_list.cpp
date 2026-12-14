#include "ContainerTestTypes.h"
#include "TestHarness.h"

#include <cppkit/container/IntrusiveList.h>

using cppkit::container::IntrusiveList;
using cppkit::test::IntrusiveItem;

TEST(IntrusiveList, PushIterateEraseAndMove) {
  IntrusiveItem first(1);
  IntrusiveItem second(2);
  IntrusiveItem third(3);

  IntrusiveList<IntrusiveItem> list;
  list.push_back(first);
  list.push_back(second);
  list.push_front(third);
  EXPECT_EQ(list.size(), std::size_t{3});
  EXPECT_EQ(list.front().value, 3);
  EXPECT_EQ(list.back().value, 2);

  int sum = 0;
  for (IntrusiveItem& item : list) {
    sum += item.value;
  }
  EXPECT_EQ(sum, 6);

  list.move_to_front(first);
  EXPECT_EQ(list.front().value, 1);
  list.move_to_back(third);
  EXPECT_EQ(list.back().value, 3);

  list.erase(second);
  EXPECT_EQ(list.size(), std::size_t{2});
  for (IntrusiveItem& item : list) {
    EXPECT_TRUE(item.value != 2);
  }

  list.clear();
  EXPECT_TRUE(list.empty());
}

TEST(IntrusiveList, EraseDuringIteration) {
  IntrusiveItem first(1);
  IntrusiveItem second(2);
  IntrusiveItem third(3);
  IntrusiveList<IntrusiveItem> list;
  list.push_back(first);
  list.push_back(second);
  list.push_back(third);

  for (auto it = list.begin(); it != list.end();) {
    if (it->value == 2) {
      it = list.erase(it);
    } else {
      ++it;
    }
  }

  EXPECT_EQ(list.size(), std::size_t{2});
  EXPECT_EQ(list.front().value, 1);
  EXPECT_EQ(list.back().value, 3);
  list.clear();
}
