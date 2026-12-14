#pragma once

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cppkit::container {

// Dynamically sized bitset backed by 64-bit words. Unlike vector<bool>, test()
// and set() return plain bool values and words() exposes storage directly.
class DynamicBitset {
 public:
  using size_type = std::size_t;
  using word_type = std::uint64_t;
  static constexpr size_type k_bits_per_word = 64;

  DynamicBitset() = default;
  explicit DynamicBitset(size_type size) { resize(size); }

  void resize(size_type size) {
    const size_type words = word_count_for(size);
    words_.resize(words, 0);
    size_ = size;
    mask_unused_bits();
  }

  void clear() noexcept {
    words_.clear();
    size_ = 0;
  }

  void reserve(size_type size) { words_.reserve(word_count_for(size)); }

  void push_back(bool value) {
    const size_type index = size_;
    resize(size_ + 1);
    set(index, value);
  }

  void pop_back() {
    assert(size_ > 0);
    --size_;
    mask_unused_bits();
  }

  void set(size_type index, bool value = true) {
    assert(index < size_);
    word_type& word = words_[index / k_bits_per_word];
    const word_type bit = word_type{1} << (index % k_bits_per_word);
    if (value) {
      word |= bit;
    } else {
      word &= ~bit;
    }
  }

  void reset(size_type index) { set(index, false); }

  void flip(size_type index) {
    assert(index < size_);
    words_[index / k_bits_per_word] ^= word_type{1} << (index % k_bits_per_word);
  }

  bool test(size_type index) const {
    assert(index < size_);
    return (words_[index / k_bits_per_word] &
            (word_type{1} << (index % k_bits_per_word))) != 0;
  }

  void set() noexcept {
    for (word_type& word : words_) {
      word = ~word_type{0};
    }
    mask_unused_bits();
  }

  void reset() noexcept {
    for (word_type& word : words_) {
      word = 0;
    }
  }

  void flip() noexcept {
    for (word_type& word : words_) {
      word = ~word;
    }
    mask_unused_bits();
  }

  size_type count() const noexcept {
    size_type result = 0;
    for (word_type word : words_) {
      result += static_cast<size_type>(std::popcount(word));
    }
    return result;
  }

  bool any() const noexcept {
    for (word_type word : words_) {
      if (word != 0) {
        return true;
      }
    }
    return false;
  }

  bool none() const noexcept { return !any(); }

  bool all() const noexcept {
    if (size_ == 0) {
      return true;
    }
    for (size_type i = 0; i + 1 < words_.size(); ++i) {
      if (words_[i] != ~word_type{0}) {
        return false;
      }
    }
    const size_type tail_bits = size_ % k_bits_per_word;
    const word_type mask =
        tail_bits == 0 ? ~word_type{0} : (word_type{1} << tail_bits) - 1;
    return words_.back() == mask;
  }

  bool operator[](size_type index) const { return test(index); }

  size_type size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  size_type word_count() const noexcept { return words_.size(); }
  std::span<const word_type> words() const noexcept {
    return std::span<const word_type>(words_.data(), words_.size());
  }

 private:
  static size_type word_count_for(size_type bits) noexcept {
    return (bits + k_bits_per_word - 1) / k_bits_per_word;
  }

  void mask_unused_bits() noexcept {
    if (words_.empty()) {
      return;
    }
    const size_type tail_bits = size_ % k_bits_per_word;
    if (tail_bits != 0) {
      words_.back() &= (word_type{1} << tail_bits) - 1;
    }
  }

  std::vector<word_type> words_;
  size_type size_ = 0;
};

}  // namespace cppkit::container
