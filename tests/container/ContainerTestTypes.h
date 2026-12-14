#pragma once

#include <cppkit/container/IntrusiveList.h>

namespace cppkit::test {

struct MoveOnly {
  explicit MoveOnly(int initial = 0) : value(initial) {}
  MoveOnly(const MoveOnly&) = delete;
  MoveOnly& operator=(const MoveOnly&) = delete;
  MoveOnly(MoveOnly&& other) noexcept : value(other.value) { other.value = -1; }
  MoveOnly& operator=(MoveOnly&& other) noexcept {
    value = other.value;
    other.value = -1;
    return *this;
  }

  int value = 0;
};

struct NoDefault {
  explicit NoDefault(int initial) : value(initial) {}
  int value = 0;
};

struct IntrusiveItem : cppkit::container::IntrusiveListNode {
  explicit IntrusiveItem(int initial) : value(initial) {}
  int value = 0;
};

}  // namespace cppkit::test
