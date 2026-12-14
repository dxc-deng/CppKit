#pragma once

#include <cppkit/container/IntrusiveList.h>

#include <cstddef>
#include <memory>
#include <unordered_map>
#include <utility>

namespace cppkit::container {

// O(1) LRU cache using an intrusive list for recency and an unordered_map for
// lookup. Capacity zero disables storage.
template <class Key, class Value>
class LruCache {
 public:
  using size_type = std::size_t;

  explicit LruCache(size_type capacity) : capacity_(capacity) {}

  LruCache(const LruCache&) = delete;
  LruCache& operator=(const LruCache&) = delete;

  Value* get(const Key& key) {
    auto it = map_.find(key);
    if (it == map_.end()) {
      return nullptr;
    }
    lru_.move_to_front(*it->second);
    return &it->second->value;
  }

  const Value* peek(const Key& key) const {
    auto it = map_.find(key);
    return it == map_.end() ? nullptr : &it->second->value;
  }

  bool contains(const Key& key) const { return map_.find(key) != map_.end(); }

  void put(const Key& key, const Value& value) { put_impl(key, value); }
  void put(const Key& key, Value&& value) { put_impl(key, std::move(value)); }

  bool erase(const Key& key) {
    auto it = map_.find(key);
    if (it == map_.end()) {
      return false;
    }
    lru_.erase(*it->second);
    map_.erase(it);
    return true;
  }

  void clear() {
    lru_.clear();
    map_.clear();
  }

  size_type size() const noexcept { return map_.size(); }
  size_type capacity() const noexcept { return capacity_; }
  bool empty() const noexcept { return map_.empty(); }

 private:
  struct Entry : IntrusiveListNode {
    template <class K, class V>
    Entry(K&& key_value, V&& mapped_value)
        : key(std::forward<K>(key_value)), value(std::forward<V>(mapped_value)) {}

    Key key;
    Value value;
  };

  template <class V>
  void put_impl(const Key& key, V&& value) {
    if (capacity_ == 0) {
      return;
    }

    auto it = map_.find(key);
    if (it != map_.end()) {
      it->second->value = std::forward<V>(value);
      lru_.move_to_front(*it->second);
      return;
    }

    if (map_.size() >= capacity_) {
      Entry& victim = lru_.back();
      lru_.erase(victim);
      map_.erase(victim.key);
    }

    auto entry = std::make_unique<Entry>(key, std::forward<V>(value));
    Entry* raw = entry.get();
    map_.emplace(raw->key, std::move(entry));
    lru_.push_front(*raw);
  }

  size_type capacity_;
  std::unordered_map<Key, std::unique_ptr<Entry>> map_;
  IntrusiveList<Entry> lru_;
};

}  // namespace cppkit::container
