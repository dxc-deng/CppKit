#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace cppkit::container {

// Vector with N elements of inline storage. The buffer stays contiguous in
// both inline and heap modes; exceeding N moves the elements to the heap.
template <class T, std::size_t N>
class SmallVector {
  static_assert(N > 0, "SmallVector requires a non-zero inline capacity");

 public:
  using value_type = T;
  using size_type = std::size_t;
  using difference_type = std::ptrdiff_t;
  using reference = T&;
  using const_reference = const T&;
  using pointer = T*;
  using const_pointer = const T*;
  using iterator = T*;
  using const_iterator = const T*;
  using allocator_type = std::allocator<T>;

  SmallVector() noexcept : data_(inline_data()), capacity_(N) {}

  SmallVector(const SmallVector& other) : data_(inline_data()), capacity_(N) {
    try {
      reserve(other.size_);
      for (const T& value : other) {
        std::construct_at(data_ + size_, value);
        ++size_;
      }
    } catch (...) {
      destroy_all();
      throw;
    }
  }

  SmallVector(SmallVector&& other) noexcept(
      std::is_nothrow_move_constructible_v<T>)
      : data_(inline_data()), capacity_(N) {
    if (other.is_inline()) {
      if constexpr (std::is_nothrow_move_constructible_v<T>) {
        for (T& value : other) {
          std::construct_at(data_ + size_, std::move(value));
          ++size_;
        }
      } else {
        try {
          for (T& value : other) {
            std::construct_at(data_ + size_, std::move(value));
            ++size_;
          }
        } catch (...) {
          destroy_all();
          throw;
        }
      }
      other.clear();
      return;
    }

    data_ = other.data_;
    size_ = other.size_;
    capacity_ = other.capacity_;
    other.data_ = other.inline_data();
    other.size_ = 0;
    other.capacity_ = N;
  }

  SmallVector& operator=(const SmallVector& other) {
    if (this == &other) {
      return *this;
    }
    clear();
    reserve(other.size_);
    for (const T& value : other) {
      std::construct_at(data_ + size_, value);
      ++size_;
    }
    return *this;
  }

  SmallVector& operator=(SmallVector&& other) {
    if (this == &other) {
      return *this;
    }
    clear();
    reserve(other.size_);
    for (T& value : other) {
      std::construct_at(data_ + size_, std::move(value));
      ++size_;
    }
    other.clear();
    return *this;
  }

  ~SmallVector() {
    destroy_all();
    if (!is_inline()) {
      allocator_.deallocate(data_, capacity_);
    }
  }

  void push_back(const T& value) { emplace_back(value); }
  void push_back(T&& value) { emplace_back(std::move(value)); }

  template <class... Args>
  T& emplace_back(Args&&... args) {
    if (size_ == capacity_) {
      grow(capacity_ * 2);
    }
    std::construct_at(data_ + size_, std::forward<Args>(args)...);
    ++size_;
    return back();
  }

  void pop_back() {
    assert(size_ > 0);
    --size_;
    std::destroy_at(data_ + size_);
  }

  iterator insert(iterator position, const T& value) {
    const size_type index = static_cast<size_type>(position - begin());
    if (size_ == capacity_) {
      grow(capacity_ * 2);
    }
    if (index == size_) {
      std::construct_at(data_ + size_, value);
      ++size_;
      return begin() + index;
    }

    std::construct_at(data_ + size_, std::move(data_[size_ - 1]));
    for (size_type i = size_ - 1; i > index; --i) {
      data_[i] = std::move(data_[i - 1]);
    }
    data_[index] = value;
    ++size_;
    return begin() + index;
  }

  iterator insert(iterator position, T&& value) {
    const size_type index = static_cast<size_type>(position - begin());
    if (size_ == capacity_) {
      grow(capacity_ * 2);
    }
    if (index == size_) {
      std::construct_at(data_ + size_, std::move(value));
      ++size_;
      return begin() + index;
    }

    std::construct_at(data_ + size_, std::move(data_[size_ - 1]));
    for (size_type i = size_ - 1; i > index; --i) {
      data_[i] = std::move(data_[i - 1]);
    }
    data_[index] = std::move(value);
    ++size_;
    return begin() + index;
  }

  iterator erase(iterator position) {
    const size_type index = static_cast<size_type>(position - begin());
    assert(index < size_);
    for (size_type i = index; i + 1 < size_; ++i) {
      data_[i] = std::move(data_[i + 1]);
    }
    --size_;
    std::destroy_at(data_ + size_);
    return begin() + index;
  }

  void resize(size_type count) {
    while (size_ > count) {
      pop_back();
    }
    reserve(count);
    while (size_ < count) {
      std::construct_at(data_ + size_);
      ++size_;
    }
  }

  void reserve(size_type new_capacity) {
    if (new_capacity > capacity_) {
      grow(new_capacity);
    }
  }

  void clear() noexcept {
    destroy_all();
    size_ = 0;
  }

  bool is_inline() const noexcept { return data_ == inline_data(); }

  T* data() noexcept { return data_; }
  const T* data() const noexcept { return data_; }
  size_type size() const noexcept { return size_; }
  size_type capacity() const noexcept { return capacity_; }
  bool empty() const noexcept { return size_ == 0; }
  static constexpr size_type inline_capacity() noexcept { return N; }

  T& operator[](size_type index) {
    assert(index < size_);
    return data_[index];
  }
  const T& operator[](size_type index) const {
    assert(index < size_);
    return data_[index];
  }

  T& front() {
    assert(size_ > 0);
    return data_[0];
  }
  const T& front() const {
    assert(size_ > 0);
    return data_[0];
  }
  T& back() {
    assert(size_ > 0);
    return data_[size_ - 1];
  }
  const T& back() const {
    assert(size_ > 0);
    return data_[size_ - 1];
  }

  iterator begin() noexcept { return data_; }
  iterator end() noexcept { return data_ + size_; }
  const_iterator begin() const noexcept { return data_; }
  const_iterator end() const noexcept { return data_ + size_; }

 private:
  T* inline_data() noexcept {
    return reinterpret_cast<T*>(inline_storage_);
  }
  const T* inline_data() const noexcept {
    return reinterpret_cast<const T*>(inline_storage_);
  }

  void destroy_all() noexcept {
    for (size_type i = 0; i < size_; ++i) {
      std::destroy_at(data_ + i);
    }
  }

  void grow(size_type new_capacity) {
    if (new_capacity < N) {
      new_capacity = N;
    }
    T* new_data = allocator_.allocate(new_capacity);
    size_type constructed = 0;
    try {
      for (; constructed < size_; ++constructed) {
        std::construct_at(new_data + constructed,
                          std::move_if_noexcept(data_[constructed]));
      }
    } catch (...) {
      for (size_type i = 0; i < constructed; ++i) {
        std::destroy_at(new_data + i);
      }
      allocator_.deallocate(new_data, new_capacity);
      throw;
    }

    destroy_all();
    if (!is_inline()) {
      allocator_.deallocate(data_, capacity_);
    }
    data_ = new_data;
    capacity_ = new_capacity;
  }

  allocator_type allocator_;
  T* data_;
  size_type size_ = 0;
  size_type capacity_;
  alignas(T) std::byte inline_storage_[sizeof(T) * N];
};

}  // namespace cppkit::container
