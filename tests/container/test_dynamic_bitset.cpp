#include "TestHarness.h"

#include <cppkit/container/DynamicBitset.h>

using cppkit::container::DynamicBitset;

TEST(DynamicBitset, SetTestCountAndWords) {
  DynamicBitset bits(130);
  EXPECT_EQ(bits.size(), std::size_t{130});
  EXPECT_EQ(bits.word_count(), std::size_t{3});
  EXPECT_TRUE(bits.none());

  bits.set(0);
  bits.set(63);
  bits.set(64);
  bits.set(129);
  EXPECT_TRUE(bits.test(0));
  EXPECT_TRUE(bits.test(63));
  EXPECT_TRUE(bits.test(64));
  EXPECT_TRUE(bits.test(129));
  EXPECT_FALSE(bits.test(1));
  EXPECT_EQ(bits.count(), std::size_t{4});
  EXPECT_TRUE(bits.any());
  EXPECT_FALSE(bits.all());

  bits.flip(1);
  EXPECT_TRUE(bits.test(1));
  bits.reset(1);
  EXPECT_FALSE(bits.test(1));

  auto words = bits.words();
  EXPECT_EQ(words.size(), std::size_t{3});
  EXPECT_EQ(words[2], std::uint64_t{1} << 1);
}

TEST(DynamicBitset, ResizePushPopAndAll) {
  DynamicBitset bits(64);
  bits.set();
  EXPECT_TRUE(bits.all());
  EXPECT_EQ(bits.count(), std::size_t{64});

  bits.resize(65);
  EXPECT_FALSE(bits.all());
  bits.set(64);
  EXPECT_TRUE(bits.all());

  bits.resize(10);
  EXPECT_EQ(bits.size(), std::size_t{10});
  EXPECT_TRUE(bits.all());

  bits.reset();
  bits.push_back(true);
  EXPECT_TRUE(bits.test(10));
  bits.pop_back();
  EXPECT_EQ(bits.size(), std::size_t{10});
  bits.clear();
  EXPECT_TRUE(bits.empty());
}

TEST(DynamicBitset, FlipAndEmptySemantics) {
  DynamicBitset empty;
  EXPECT_TRUE(empty.none());
  EXPECT_TRUE(empty.all());
  EXPECT_EQ(empty.count(), std::size_t{0});

  DynamicBitset bits(3);
  bits.flip();
  EXPECT_EQ(bits.count(), std::size_t{3});
  bits.reset();
  EXPECT_TRUE(bits.none());
}
