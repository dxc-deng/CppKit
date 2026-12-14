#pragma once

#include <cassert>
#include <cstddef>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace cppkit::container {

// Chunked vector with stable element addresses. Appending never relocates
// existing elements; chunks are allocated as needed.
template <class T, std::size_t ChunkSize = 256>
class SegmentedVector {
  static_assert(ChunkSize > 0, "SegmentedVector requires a non-zero chunk size");

 public:
  using value_type = T;
  using size_type = std::size_t;
  using difference_type = std::ptrdiff_t;
  using reference = T&;
  using const_reference = const T&;

  SegmentedVector() = default;

  SegmentedVector(const SegmentedVector&) = delete;
  SegmentedVector& operator=(const SegmentedVector&) = delete;
  SegmentedVector(SegmentedVector&&) noexcept = default;
  SegmentedVector& operator=(SegmentedVector&&) noexcept = default;
  ~SegmentedVector() = default;

  template <class... Args>
  T& emplace_back(Args&&... args) {
    if (chunks_.empty() || chunks_.back()->used == ChunkSize) {
      chunks_.push_back(std::make_unique<Chunk>());
    }
    Chunk& chunk = *chunks_.back();
    T* slot = chunk.slot(chunk.used);
    std::construct_at(slot, std::forward<Args>(args)...);
    ++chunk.used;
    ++size_;
    return *slot;
  }

  void push_back(const T& value) { emplace_back(value); }
  void push_back(T&& value) { emplace_back(std::move(value)); }

  void pop_back() {
    assert(size_ > 0);
    Chunk& chunk = *chunks_.back();
    --chunk.used;
    std::destroy_at(chunk.slot(chunk.used));
    --size_;
    if (chunk.used == 0 && chunks_.size() > 1) {
      chunks_.pop_back();
    }
  }

  void clear() noexcept {
    chunks_.clear();
    size_ = 0;
  }

  T& operator[](size_type index) {
    assert(index < size_);
    return *chunks_[index / ChunkSize]->slot(index % ChunkSize);
  }
  const T& operator[](size_type index) const {
    assert(index < size_);
    return *chunks_[index / ChunkSize]->slot(index % ChunkSize);
  }

  T& front() {
    assert(size_ > 0);
    return (*this)[0];
  }
  const T& front() const {
    assert(size_ > 0);
    return (*this)[0];
  }
  T& back() {
    assert(size_ > 0);
    return (*this)[size_ - 1];
  }
  const T& back() const {
    assert(size_ > 0);
    return (*this)[size_ - 1];
  }

  size_type size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  size_type chunk_count() const noexcept { return chunks_.size(); }
  static constexpr size_type chunk_capacity() noexcept { return ChunkSize; }

  void reserve_chunks(size_type count) { chunks_.reserve(count); }

  class iterator {
   public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = T*;
    using reference = T&;

    iterator() = default;
    iterator(SegmentedVector* owner, size_type index) : owner_(owner), index_(index) {}

    reference operator*() const { return (*owner_)[index_]; }
    pointer operator->() const { return &(*owner_)[index_]; }

    iterator& operator++() {
      ++index_;
      return *this;
    }
    iterator operator++(int) {
      iterator copy = *this;
      ++*this;
      return copy;
    }

    friend bool operator==(const iterator& lhs, const iterator& rhs) {
      return lhs.owner_ == rhs.owner_ && lhs.index_ == rhs.index_;
    }
    friend bool operator!=(const iterator& lhs, const iterator& rhs) {
      return !(lhs == rhs);
    }

   private:
    SegmentedVector* owner_ = nullptr;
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
    const_iterator(const SegmentedVector* owner, size_type index)
        : owner_(owner), index_(index) {}

    reference operator*() const { return (*owner_)[index_]; }
    pointer operator->() const { return &(*owner_)[index_]; }

    const_iterator& operator++() {
      ++index_;
      return *this;
    }
    const_iterator operator++(int) {
      const_iterator copy = *this;
      ++*this;
      return copy;
    }

    friend bool operator==(const const_iterator& lhs, const const_iterator& rhs) {
      return lhs.owner_ == rhs.owner_ && lhs.index_ == rhs.index_;
    }
    friend bool operator!=(const const_iterator& lhs, const const_iterator& rhs) {
      return !(lhs == rhs);
    }

   private:
    const SegmentedVector* owner_ = nullptr;
    size_type index_ = 0;
  };

  iterator begin() noexcept { return iterator(this, 0); }
  iterator end() noexcept { return iterator(this, size_); }
  const_iterator begin() const noexcept { return const_iterator(this, 0); }
  const_iterator end() const noexcept { return const_iterator(this, size_); }

 private:
  struct Chunk {
    Chunk()
        : storage(static_cast<std::byte*>(
              ::operator new(sizeof(T) * ChunkSize, std::align_val_t{alignof(T)}))) {}

    ~Chunk() {
      for (size_type i = 0; i < used; ++i) {
        std::destroy_at(slot(i));
      }
      ::operator delete(storage, std::align_val_t{alignof(T)});
    }

    Chunk(const Chunk&) = delete;
    Chunk& operator=(const Chunk&) = delete;

    T* slot(size_type index) noexcept {
      return std::launder(reinterpret_cast<T*>(storage) + index);
    }
    const T* slot(size_type index) const noexcept {
      return std::launder(reinterpret_cast<const T*>(storage) + index);
    }

    std::byte* storage;
    size_type used = 0;
  };

  std::vector<std::unique_ptr<Chunk>> chunks_;
  size_type size_ = 0;
};

}  // namespace cppkit::container
