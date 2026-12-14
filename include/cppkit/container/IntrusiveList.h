#pragma once

#include <cassert>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace cppkit::container {

// Base hook for IntrusiveList. T must derive publicly from this type.
struct IntrusiveListNode {
  IntrusiveListNode* prev = this;
  IntrusiveListNode* next = this;
  bool linked = false;

  IntrusiveListNode() = default;
  IntrusiveListNode(const IntrusiveListNode&) = delete;
  IntrusiveListNode& operator=(const IntrusiveListNode&) = delete;

  ~IntrusiveListNode() { assert(!linked && "intrusive node destroyed while linked"); }
};

// Doubly-linked list that never allocates. Ownership stays with the caller:
// erase/unlink does not destroy the element.
template <class T>
  requires std::derived_from<T, IntrusiveListNode>
class IntrusiveList {
 public:
  using value_type = T;
  using size_type = std::size_t;

  template <bool Const>
  class Iterator {
   public:
    using iterator_category = std::bidirectional_iterator_tag;
    using value_type = T;
    using difference_type = std::ptrdiff_t;
    using pointer = std::conditional_t<Const, const T*, T*>;
    using reference = std::conditional_t<Const, const T&, T&>;

    using Node = std::conditional_t<Const, const IntrusiveListNode, IntrusiveListNode>;

    Iterator() = default;
    explicit Iterator(Node* node) : node_(node) {}

    template <bool OtherConst>
      requires(Const && !OtherConst)
    Iterator(const Iterator<OtherConst>& other) : node_(other.node()) {}

    reference operator*() const { return static_cast<reference>(*node_); }
    pointer operator->() const { return static_cast<pointer>(node_); }

    Iterator& operator++() {
      node_ = node_->next;
      return *this;
    }
    Iterator operator++(int) {
      Iterator copy = *this;
      ++*this;
      return copy;
    }
    Iterator& operator--() {
      node_ = node_->prev;
      return *this;
    }
    Iterator operator--(int) {
      Iterator copy = *this;
      --*this;
      return copy;
    }

    friend bool operator==(const Iterator& lhs, const Iterator& rhs) {
      return lhs.node_ == rhs.node_;
    }
    friend bool operator!=(const Iterator& lhs, const Iterator& rhs) {
      return !(lhs == rhs);
    }

    Node* node() const noexcept { return node_; }

   private:
    Node* node_ = nullptr;
  };

  using iterator = Iterator<false>;
  using const_iterator = Iterator<true>;

  IntrusiveList() = default;

  IntrusiveList(const IntrusiveList&) = delete;
  IntrusiveList& operator=(const IntrusiveList&) = delete;
  IntrusiveList(IntrusiveList&&) = delete;
  IntrusiveList& operator=(IntrusiveList&&) = delete;

  ~IntrusiveList() { clear(); }

  void push_front(T& value) { link_before(root_.next, node_of(value)); }
  void push_back(T& value) { link_before(&root_, node_of(value)); }

  void move_to_front(T& value) {
    auto* node = node_of(value);
    assert(node->linked);
    unlink(node);
    link_before(root_.next, node);
  }

  void move_to_back(T& value) {
    auto* node = node_of(value);
    assert(node->linked);
    unlink(node);
    link_before(&root_, node);
  }

  void erase(T& value) {
    auto* node = node_of(value);
    assert(node->linked);
    unlink(node);
  }

  iterator erase(iterator position) {
    auto* node = position.node();
    assert(node != &root_ && node->linked);
    auto* next = node->next;
    unlink(node);
    return iterator(next);
  }

  T& front() {
    assert(!empty());
    return static_cast<T&>(*root_.next);
  }
  const T& front() const {
    assert(!empty());
    return static_cast<const T&>(*root_.next);
  }
  T& back() {
    assert(!empty());
    return static_cast<T&>(*root_.prev);
  }
  const T& back() const {
    assert(!empty());
    return static_cast<const T&>(*root_.prev);
  }

  void clear() noexcept {
    IntrusiveListNode* node = root_.next;
    while (node != &root_) {
      IntrusiveListNode* next = node->next;
      node->prev = node;
      node->next = node;
      node->linked = false;
      node = next;
    }
    root_.prev = &root_;
    root_.next = &root_;
    size_ = 0;
  }

  bool empty() const noexcept { return size_ == 0; }
  size_type size() const noexcept { return size_; }

  iterator begin() noexcept { return iterator(root_.next); }
  iterator end() noexcept { return iterator(&root_); }
  const_iterator begin() const noexcept { return const_iterator(root_.next); }
  const_iterator end() const noexcept { return const_iterator(&root_); }

 private:
  static IntrusiveListNode* node_of(T& value) noexcept {
    return static_cast<IntrusiveListNode*>(&value);
  }

  void link_before(IntrusiveListNode* position, IntrusiveListNode* node) {
    assert(!node->linked && "intrusive node inserted into multiple lists");
    node->prev = position->prev;
    node->next = position;
    position->prev->next = node;
    position->prev = node;
    node->linked = true;
    ++size_;
  }

  void unlink(IntrusiveListNode* node) noexcept {
    node->prev->next = node->next;
    node->next->prev = node->prev;
    node->prev = node;
    node->next = node;
    node->linked = false;
    --size_;
  }

  IntrusiveListNode root_;
  size_type size_ = 0;
};

}  // namespace cppkit::container
