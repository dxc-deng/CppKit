#pragma once

#include <cppkit/container/SmallVector.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <tuple>
#include <type_traits>
#include <utility>

namespace cppkit::container {

// Sorted, contiguous map for small entry counts. N entries live inline; larger
// maps spill to the heap through SmallVector.
template <class Key, class Value, std::size_t N,
          class Compare = std::less<Key>>
class SmallFlatMap {
 public:
  using key_type = Key;
  using mapped_type = Value;
  using value_type = std::pair<Key, Value>;
  using size_type = std::size_t;
  using iterator = typename SmallVector<value_type, N>::iterator;
  using const_iterator = typename SmallVector<value_type, N>::const_iterator;

  SmallFlatMap() = default;
  explicit SmallFlatMap(Compare compare) : compare_(std::move(compare)) {}

  iterator begin() noexcept { return entries_.begin(); }
  iterator end() noexcept { return entries_.end(); }
  const_iterator begin() const noexcept { return entries_.begin(); }
  const_iterator end() const noexcept { return entries_.end(); }

  iterator find(const Key& key) {
    auto it = lower_bound(key);
    return it != end() && !compare_(key, it->first) ? it : end();
  }

  const_iterator find(const Key& key) const {
    auto it = lower_bound(key);
    return it != end() && !compare_(key, it->first) ? it : end();
  }

  bool contains(const Key& key) const { return find(key) != end(); }

  Value& operator[](const Key& key) {
    auto it = find(key);
    if (it != end()) {
      return it->second;
    }
    return entries_.insert(lower_bound(key), value_type(key, Value{}))->second;
  }

  template <class... Args>
  std::pair<iterator, bool> try_emplace(const Key& key, Args&&... args) {
    auto it = lower_bound(key);
    if (it != end() && !compare_(key, it->first)) {
      return {it, false};
    }
    auto inserted = entries_.insert(
        it, value_type(std::piecewise_construct, std::forward_as_tuple(key),
                       std::forward_as_tuple(std::forward<Args>(args)...)));
    return {inserted, true};
  }

  template <class... Args>
  std::pair<iterator, bool> try_emplace(Key&& key, Args&&... args) {
    auto it = lower_bound(key);
    if (it != end() && !compare_(key, it->first)) {
      return {it, false};
    }
    auto inserted = entries_.insert(
        it, value_type(std::piecewise_construct,
                       std::forward_as_tuple(std::move(key)),
                       std::forward_as_tuple(std::forward<Args>(args)...)));
    return {inserted, true};
  }

  std::pair<iterator, bool> insert_or_assign(const Key& key, const Value& value) {
    auto it = find(key);
    if (it != end()) {
      it->second = value;
      return {it, false};
    }
    return {entries_.insert(lower_bound(key), value_type(key, value)), true};
  }

  std::pair<iterator, bool> insert_or_assign(const Key& key, Value&& value) {
    auto it = find(key);
    if (it != end()) {
      it->second = std::move(value);
      return {it, false};
    }
    return {entries_.insert(lower_bound(key),
                            value_type(key, std::move(value))),
            true};
  }

  size_type erase(const Key& key) {
    auto it = find(key);
    if (it == end()) {
      return 0;
    }
    entries_.erase(it);
    return 1;
  }

  iterator erase(iterator position) { return entries_.erase(position); }

  void clear() noexcept { entries_.clear(); }
  void reserve(size_type capacity) { entries_.reserve(capacity); }
  size_type size() const noexcept { return entries_.size(); }
  size_type capacity() const noexcept { return entries_.capacity(); }
  bool empty() const noexcept { return entries_.empty(); }
  bool is_inline() const noexcept { return entries_.is_inline(); }

 private:
  iterator lower_bound(const Key& key) {
    return std::lower_bound(begin(), end(), key,
                            [this](const value_type& entry, const Key& value) {
                              return compare_(entry.first, value);
                            });
  }

  const_iterator lower_bound(const Key& key) const {
    return std::lower_bound(begin(), end(), key,
                            [this](const value_type& entry, const Key& value) {
                              return compare_(entry.first, value);
                            });
  }

  [[no_unique_address]] Compare compare_{};
  SmallVector<value_type, N> entries_;
};

template <class Key, std::size_t N, class Compare = std::less<Key>>
class SmallFlatSet {
 public:
  using key_type = Key;
  using value_type = Key;
  using size_type = std::size_t;
  using iterator = typename SmallVector<Key, N>::iterator;
  using const_iterator = typename SmallVector<Key, N>::const_iterator;

  SmallFlatSet() = default;
  explicit SmallFlatSet(Compare compare) : compare_(std::move(compare)) {}

  iterator begin() noexcept { return keys_.begin(); }
  iterator end() noexcept { return keys_.end(); }
  const_iterator begin() const noexcept { return keys_.begin(); }
  const_iterator end() const noexcept { return keys_.end(); }

  iterator find(const Key& key) {
    auto it = lower_bound(key);
    return it != end() && !compare_(key, *it) ? it : end();
  }

  const_iterator find(const Key& key) const {
    auto it = lower_bound(key);
    return it != end() && !compare_(key, *it) ? it : end();
  }

  bool contains(const Key& key) const { return find(key) != end(); }

  std::pair<iterator, bool> insert(const Key& key) {
    auto it = lower_bound(key);
    if (it != end() && !compare_(key, *it)) {
      return {it, false};
    }
    return {keys_.insert(it, key), true};
  }

  std::pair<iterator, bool> insert(Key&& key) {
    auto it = lower_bound(key);
    if (it != end() && !compare_(key, *it)) {
      return {it, false};
    }
    return {keys_.insert(it, std::move(key)), true};
  }

  size_type erase(const Key& key) {
    auto it = find(key);
    if (it == end()) {
      return 0;
    }
    keys_.erase(it);
    return 1;
  }

  iterator erase(iterator position) { return keys_.erase(position); }

  void clear() noexcept { keys_.clear(); }
  void reserve(size_type capacity) { keys_.reserve(capacity); }
  size_type size() const noexcept { return keys_.size(); }
  size_type capacity() const noexcept { return keys_.capacity(); }
  bool empty() const noexcept { return keys_.empty(); }
  bool is_inline() const noexcept { return keys_.is_inline(); }

 private:
  iterator lower_bound(const Key& key) {
    return std::lower_bound(begin(), end(), key, compare_);
  }
  const_iterator lower_bound(const Key& key) const {
    return std::lower_bound(begin(), end(), key, compare_);
  }

  [[no_unique_address]] Compare compare_{};
  SmallVector<Key, N> keys_;
};

}  // namespace cppkit::container
