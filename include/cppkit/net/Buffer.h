#pragma once

#include <cppkit/net/Platform.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cppkit::net {

// A byte stream buffer with separate reader/writer indices:
//
//   +-------------------+------------------+------------------+
//   | prependable bytes |  readable bytes  |  writable bytes  |
//   +-------------------+------------------+------------------+
//   0          reader_index_        writer_index_            size()
class Buffer {
 public:
  static constexpr size_t k_cheap_prepend = 8;
  static constexpr size_t k_initial_size = 1024;

  explicit Buffer(size_t initial_size = k_initial_size);

  size_t readable_bytes() const noexcept { return writer_index_ - reader_index_; }
  size_t writable_bytes() const noexcept { return buffer_.size() - writer_index_; }
  size_t prependable_bytes() const noexcept { return reader_index_; }

  const char* peek() const noexcept { return begin() + reader_index_; }
  std::string_view view() const noexcept { return {peek(), readable_bytes()}; }

  const char* find_crlf() const noexcept;
  const char* find_eol() const noexcept;

  void retrieve(size_t len) noexcept;
  void retrieve_all() noexcept;
  std::string retrieve_as_string(size_t len);
  std::string retrieve_all_as_string();

  void append(std::string_view data) { append(data.data(), data.size()); }
  void append(const void* data, size_t len);
  void prepend(const void* data, size_t len);

  void ensure_writable_bytes(size_t len) {
    if (writable_bytes() < len) {
      make_space(len);
    }
  }

  char* begin_write() noexcept { return begin() + writer_index_; }
  const char* begin_write() const noexcept { return begin() + writer_index_; }
  void has_written(size_t len) noexcept;

  void swap(Buffer& rhs) noexcept;

  // Reads from fd into the buffer. Returns the number of bytes read, 0 on EOF,
  // -1 on error with the socket error stored in *saved_errno.
  io_size read_fd(socket_t fd, int* saved_errno);

 private:
  char* begin() noexcept { return buffer_.data(); }
  const char* begin() const noexcept { return buffer_.data(); }

  void make_space(size_t len);

  std::vector<char> buffer_;
  size_t reader_index_ = k_cheap_prepend;
  size_t writer_index_ = k_cheap_prepend;
};

}  // namespace cppkit::net