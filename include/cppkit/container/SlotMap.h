#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace cppkit::container {

struct SlotKey {
  std::uint32_t index = 0;
  std::uint32_t generation = 0;

  friend bool operator==(SlotKey, SlotKey) = default;
};

// Dense object storage with stable, generational handles. Erasing invalidates
// only that key; slots are reused with a new generation.
template <class T>
class SlotMap {
 public:
  using value_type = T;
  using size_type = std::size_t;

  SlotMap() = default;

  SlotMap(const SlotMap&) = delete;
  SlotMap& operator=(const SlotMap&) = delete;
  SlotMap(SlotMap&&) noexcept = default;
  SlotMap& operator=(SlotMap&&) noexcept = default;

  SlotKey insert(const T& value) { return emplace(value); }
  SlotKey insert(T&& value) { return emplace(std::move(value)); }

  template <class... Args>
  SlotKey emplace(Args&&... args) {
    std::uint32_t index = 0;
    if (!free_.empty()) {
      index = free_.back();
      try {
        slots_[index].emplace(std::forward<Args>(args)...);
      } catch (...) {
        throw;
      }
      free_.pop_back();
    } else {
      index = static_cast<std::uint32_t>(slots_.size());
      slots_.emplace_back(std::in_place, std::forward<Args>(args)...);
      generations_.push_back(1);
    }
    ++size_;
    return SlotKey{index, generations_[index]};
  }

  T* try_get(SlotKey key) noexcept {
    if (!valid(key)) {
      return nullptr;
    }
    return &*slots_[key.index];
  }

  const T* try_get(SlotKey key) const noexcept {
    if (!valid(key)) {
      return nullptr;
    }
    return &*slots_[key.index];
  }

  bool contains(SlotKey key) const noexcept { return valid(key); }

  bool erase(SlotKey key) {
    if (!valid(key)) {
      return false;
    }
    slots_[key.index].reset();
    bump_generation(static_cast<std::uint32_t>(key.index));
    free_.push_back(key.index);
    --size_;
    return true;
  }

  void reserve(size_type capacity) {
    slots_.reserve(capacity);
    generations_.reserve(capacity);
    free_.reserve(capacity);
  }

  // Invalidates all existing keys.
  void clear() noexcept {
    for (size_type i = 0; i < slots_.size(); ++i) {
      if (slots_[i].has_value()) {
        bump_generation(static_cast<std::uint32_t>(i));
      }
      slots_[i].reset();
    }
    free_.clear();
    free_.reserve(slots_.size());
    for (size_type i = 0; i < slots_.size(); ++i) {
      free_.push_back(static_cast<std::uint32_t>(i));
    }
    size_ = 0;
  }

  size_type size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  size_type capacity() const noexcept { return slots_.size(); }

  class iterator {
   public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = T*;
    using reference = T&;

    iterator() = default;
    iterator(SlotMap* map, size_type index) : map_(map), index_(index) {
      skip();
    }

    reference operator*() const { return *map_->slots_[index_]; }
    pointer operator->() const { return &*map_->slots_[index_]; }

    iterator& operator++() {
      ++index_;
      skip();
      return *this;
    }
    iterator operator++(int) {
      iterator copy = *this;
      ++*this;
      return copy;
    }

    friend bool operator==(const iterator& lhs, const iterator& rhs) {
      return lhs.map_ == rhs.map_ && lhs.index_ == rhs.index_;
    }
    friend bool operator!=(const iterator& lhs, const iterator& rhs) {
      return !(lhs == rhs);
    }

   private:
    void skip() {
      while (map_ != nullptr && index_ < map_->slots_.size() &&
             !map_->slots_[index_].has_value()) {
        ++index_;
      }
    }

    SlotMap* map_ = nullptr;
    size_type index_ = 0;
  };

  class const_iterator {
   public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = const T*;
    using reference = const T&;

    const_iterator() = default;
    const_iterator(const SlotMap* map, size_type index) : map_(map), index_(index) {
      skip();
    }

    reference operator*() const { return *map_->slots_[index_]; }
    pointer operator->() const { return &*map_->slots_[index_]; }

    const_iterator& operator++() {
      ++index_;
      skip();
      return *this;
    }
    const_iterator operator++(int) {
      const_iterator copy = *this;
      ++*this;
      return copy;
    }

    friend bool operator==(const const_iterator& lhs, const const_iterator& rhs) {
      return lhs.map_ == rhs.map_ && lhs.index_ == rhs.index_;
    }
    friend bool operator!=(const const_iterator& lhs, const const_iterator& rhs) {
      return !(lhs == rhs);
    }

   private:
    void skip() {
      while (map_ != nullptr && index_ < map_->slots_.size() &&
             !map_->slots_[index_].has_value()) {
        ++index_;
      }
    }

    const SlotMap* map_ = nullptr;
    size_type index_ = 0;
  };

  iterator begin() noexcept { return iterator(this, 0); }
  iterator end() noexcept { return iterator(this, slots_.size()); }
  const_iterator begin() const noexcept { return const_iterator(this, 0); }
  const_iterator end() const noexcept { return const_iterator(this, slots_.size()); }

 private:
  bool valid(SlotKey key) const noexcept {
    return key.index < slots_.size() && slots_[key.index].has_value() &&
           generations_[key.index] == key.generation;
  }

  void bump_generation(std::uint32_t index) noexcept {
    ++generations_[index];
    if (generations_[index] == 0) {
      generations_[index] = 1;
    }
  }

  std::vector<std::optional<T>> slots_;
  std::vector<std::uint32_t> generations_;
  std::vector<std::uint32_t> free_;
  size_type size_ = 0;
};

}  // namespace cppkit::container

namespace std {

template <>
struct hash<cppkit::container::SlotKey> {
  std::size_t operator()(cppkit::container::SlotKey key) const noexcept {
    std::size_t seed = std::hash<std::uint32_t>{}(key.index);
    seed ^= std::hash<std::uint32_t>{}(key.generation) + 0x9e3779b9U +
            (seed << 6U) + (seed >> 2U);
    return seed;
  }
};

}  // namespace std
