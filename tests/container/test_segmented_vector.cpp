#include "ContainerTestTypes.h"
#include "TestHarness.h"

#include <cppkit/container/SegmentedVector.h>

#include <memory>

using cppkit::container::SegmentedVector;
using cppkit::test::MoveOnly;
using cppkit::test::NoDefault;

TEST(SegmentedVector, StableAddressesAndIteration) {
  SegmentedVector<int, 4> values;
  for (int i = 0; i < 10; ++i) {
    values.push_back(i);
  }
  const int* first = &values[0];
  const int* third = &values[2];
  values.push_back(10);
  EXPECT_TRUE(first == &values[0]);
  EXPECT_TRUE(third == &values[2]);
  EXPECT_EQ(values.chunk_count(), std::size_t{3});

  int expected = 0;
  for (int value : values) {
    EXPECT_EQ(value, expected++);
  }
  EXPECT_EQ(expected, 11);

  values.pop_back();
  EXPECT_EQ(values.size(), std::size_t{10});
  EXPECT_EQ(values.back(), 9);
}

TEST(SegmentedVector, NonDefaultAndMoveOnly) {
  SegmentedVector<NoDefault, 2> objects;
  objects.emplace_back(1);
  objects.emplace_back(2);
  objects.emplace_back(3);
  EXPECT_EQ(objects[0].value, 1);
  EXPECT_EQ(objects[2].value, 3);

  SegmentedVector<MoveOnly, 2> move_only;
  move_only.emplace_back(5);
  move_only.emplace_back(6);
  EXPECT_EQ(move_only[1].value, 6);

  move_only.clear();
  EXPECT_TRUE(move_only.empty());
}
