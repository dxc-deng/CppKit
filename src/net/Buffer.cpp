#include <cppkit/net/Buffer.h>

#include <cppkit/net/SocketsOps.h>

#ifndef _WIN32
#include <sys/uio.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstring>

namespace cppkit::net {

Buffer::Buffer(size_t initial_size)
    : buffer_(k_cheap_prepend + initial_size), reader_index_(k_cheap_prepend), writer_index_(k_cheap_prepend) {}

const char* Buffer::find_crlf() const noexcept {
  static constexpr char k_crlf[] = "\r\n";
  const char* begin = peek();
  const char* end = begin_write();
  const char* crlf = std::search(begin, end, k_crlf, k_crlf + 2);
  return crlf == end ? nullptr : crlf;
}

const char* Buffer::find_eol() const noexcept {
  const char* begin = peek();
  const char* end = begin_write();
  const char* eol = std::find(begin, end, '\n');
  return eol == end ? nullptr : eol;
}

void Buffer::retrieve(size_t len) noexcept {
  assert(len <= readable_bytes());
  if (len < readable_bytes()) {
    reader_index_ += len;
  } else {
    retrieve_all();
  }
}

void Buffer::retrieve_all() noexcept {
  reader_index_ = k_cheap_prepend;
  writer_index_ = k_cheap_prepend;
}

std::string Buffer::retrieve_as_string(size_t len) {
  assert(len <= readable_bytes());
  std::string result(peek(), len);
  retrieve(len);
  return result;
}

std::string Buffer::retrieve_all_as_string() {
  return retrieve_as_string(readable_bytes());
}

void Buffer::append(const void* data, size_t len) {
  ensure_writable_bytes(len);
  std::memcpy(begin_write(), data, len);
  has_written(len);
}

void Buffer::prepend(const void* data, size_t len) {
  assert(len <= prependable_bytes());
  reader_index_ -= len;
  std::memcpy(begin() + reader_index_, data, len);
}

void Buffer::has_written(size_t len) noexcept {
  assert(len <= writable_bytes());
  writer_index_ += len;
}

void Buffer::swap(Buffer& rhs) noexcept {
  buffer_.swap(rhs.buffer_);
  std::swap(reader_index_, rhs.reader_index_);
  std::swap(writer_index_, rhs.writer_index_);
}

void Buffer::make_space(size_t len) {
  if (writable_bytes() + prependable_bytes() < len + k_cheap_prepend) {
    buffer_.resize(writer_index_ + len);
  } else {
    const size_t readable = readable_bytes();
    std::memmove(begin() + k_cheap_prepend, begin() + reader_index_, readable);
    reader_index_ = k_cheap_prepend;
    writer_index_ = k_cheap_prepend + readable;
    assert(writable_bytes() >= len);
  }
}

io_size Buffer::read_fd(socket_t fd, int* saved_errno) {
  char extra_buffer[65536];
  const size_t writable = writable_bytes();
  io_size n = -1;

#ifdef _WIN32
  WSABUF vec[2];
  vec[0].buf = begin() + writer_index_;
  vec[0].len = static_cast<ULONG>(writable);
  vec[1].buf = extra_buffer;
  vec[1].len = sizeof(extra_buffer);

  const DWORD iov_count = writable < sizeof(extra_buffer) ? 2 : 1;
  DWORD received = 0;
  DWORD flags = 0;
  if (::WSARecv(fd, vec, iov_count, &received, &flags, nullptr, nullptr) == SOCKET_ERROR) {
    *saved_errno = sockets::last_error();
    return -1;
  }
  n = static_cast<io_size>(received);
#else
  struct iovec vec[2];
  vec[0].iov_base = begin() + writer_index_;
  vec[0].iov_len = writable;
  vec[1].iov_base = extra_buffer;
  vec[1].iov_len = sizeof(extra_buffer);

  const int iov_count = writable < sizeof(extra_buffer) ? 2 : 1;
  n = ::readv(fd, vec, iov_count);
  if (n < 0) {
    *saved_errno = errno;
    return n;
  }
#endif

  if (static_cast<size_t>(n) <= writable) {
    writer_index_ += static_cast<size_t>(n);
  } else {
    writer_index_ = buffer_.size();
    append(extra_buffer, static_cast<size_t>(n) - writable);
  }
  return n;
}

}  // namespace cppkit::net