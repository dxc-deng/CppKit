#include "ContainerTestTypes.h"
#include "TestHarness.h"

#include <cppkit/container/SmallVector.h>

#include <string>
#include <utility>

using cppkit::container::SmallVector;
using cppkit::test::MoveOnly;

TEST(SmallVector, InlineAndHeapGrowth) {
  SmallVector<int, 4> values;
  EXPECT_TRUE(values.is_inline());
  EXPECT_EQ(values.capacity(), std::size_t{4});

  for (int i = 0; i < 4; ++i) {
    values.push_back(i);
  }
  EXPECT_TRUE(values.is_inline());
  EXPECT_EQ(values.size(), std::size_t{4});

  values.push_back(4);
  EXPECT_FALSE(values.is_inline());
  EXPECT_TRUE(values.capacity() >= 5);
  for (int i = 0; i < 5; ++i) {
    EXPECT_EQ(values[static_cast<std::size_t>(i)], i);
  }
}

TEST(SmallVector, InsertEraseResizeAndClear) {
  SmallVector<int, 2> values;
  values.push_back(1);
  values.push_back(3);
  values.insert(values.begin() + 1, 2);
  EXPECT_EQ(values.size(), std::size_t{3});
  EXPECT_EQ(values[0], 1);
  EXPECT_EQ(values[1], 2);
  EXPECT_EQ(values[2], 3);

  values.erase(values.begin() + 1);
  EXPECT_EQ(values.size(), std::size_t{2});
  EXPECT_EQ(values[1], 3);

  values.resize(5);
  EXPECT_EQ(values.size(), std::size_t{5});
  EXPECT_EQ(values[3], 0);
  values.resize(1);
  EXPECT_EQ(values.size(), std::size_t{1});

  values.clear();
  EXPECT_TRUE(values.empty());
}

TEST(SmallVector, CopyMoveAndMoveOnly) {
  SmallVector<std::string, 2> source;
  source.push_back("a");
  source.push_back("b");
  source.push_back("c");

  SmallVector<std::string, 2> copy = source;
  EXPECT_EQ(copy.size(), std::size_t{3});
  EXPECT_EQ(copy[2], std::string("c"));

  SmallVector<std::string, 2> moved = std::move(copy);
  EXPECT_EQ(moved.size(), std::size_t{3});
  EXPECT_EQ(moved[0], std::string("a"));

  SmallVector<MoveOnly, 1> objects;
  objects.emplace_back(7);
  objects.emplace_back(8);
  EXPECT_EQ(objects[0].value, 7);
  EXPECT_EQ(objects[1].value, 8);
  objects.pop_back();
  EXPECT_EQ(objects.size(), std::size_t{1});
}
