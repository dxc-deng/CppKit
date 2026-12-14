#include "ContainerTestTypes.h"
#include "TestHarness.h"

#include <cppkit/Error.h>
#include <cppkit/container/RingBuffer.h>

#include <utility>

using cppkit::container::RingBuffer;
using cppkit::test::MoveOnly;

namespace {

int pop_int(RingBuffer<int>& buffer) {
  auto value = buffer.try_pop();
  EXPECT_TRUE(value.has_value());
  return value.value_or(-1);
}

}  // namespace

TEST(RingBuffer, FifoAndOverflow) {
  RingBuffer<int> buffer(3);
  EXPECT_TRUE(buffer.try_push(1).has_value());
  EXPECT_TRUE(buffer.try_push(2).has_value());
  EXPECT_TRUE(buffer.try_push(3).has_value());
  EXPECT_TRUE(buffer.full());

  auto overflow = buffer.try_push(4);
  EXPECT_FALSE(overflow.has_value());
  EXPECT_EQ(overflow.error().code(), cppkit::make_error_code(cppkit::errc::k_overflow));

  EXPECT_EQ(pop_int(buffer), 1);
  EXPECT_TRUE(buffer.try_push(4).has_value());
  EXPECT_EQ(pop_int(buffer), 2);
  EXPECT_EQ(pop_int(buffer), 3);
  EXPECT_EQ(pop_int(buffer), 4);
  EXPECT_TRUE(buffer.empty());
  EXPECT_FALSE(buffer.try_pop().has_value());
}

TEST(RingBuffer, WrapAndContiguousFront) {
  RingBuffer<int> buffer(4);
  buffer.try_push(1);
  buffer.try_push(2);
  buffer.try_push(3);
  EXPECT_EQ(pop_int(buffer), 1);
  buffer.try_push(4);
  buffer.try_push(5);

  auto span = buffer.contiguous_front();
  EXPECT_EQ(span.size(), std::size_t{3});
  EXPECT_EQ(span[0], 2);
  EXPECT_EQ(span[2], 4);

  EXPECT_EQ(buffer[0], 2);
  EXPECT_EQ(buffer[3], 5);
}

TEST(RingBuffer, OverwriteAndMoveOnly) {
  RingBuffer<int> buffer(2);
  EXPECT_FALSE(buffer.push_overwrite(1));
  EXPECT_FALSE(buffer.push_overwrite(2));
  EXPECT_TRUE(buffer.push_overwrite(3));
  EXPECT_EQ(pop_int(buffer), 2);
  EXPECT_EQ(pop_int(buffer), 3);

  RingBuffer<MoveOnly> objects(2);
  EXPECT_TRUE(objects.try_emplace(7).has_value());
  EXPECT_TRUE(objects.try_emplace(8).has_value());
  auto value = objects.try_pop();
  EXPECT_TRUE(value.has_value());
  EXPECT_EQ(value->value, 7);
}
