#include "TestHarness.h"

#include <cppkit/net/Buffer.h>
#include <cppkit/net/SocketsOps.h>

#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

using cppkit::net::Buffer;
using cppkit::net::io_size;
using cppkit::net::k_invalid_socket;
using cppkit::net::socket_t;

namespace {

void write_all(socket_t fd, const void* data, size_t len) {
  const auto* bytes = static_cast<const char*>(data);
  size_t written = 0;
  while (written < len) {
    const io_size n = cppkit::net::sockets::write(fd, bytes + written, len - written);
    if (n < 0) {
      const int error = cppkit::net::sockets::last_error();
      if (cppkit::net::sockets::is_interrupted(error) ||
          cppkit::net::sockets::is_would_block(error)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
      throw std::runtime_error("write to socket pair failed");
    }
    written += static_cast<size_t>(n);
  }
}

// A connected, non-blocking socket pair. Using sockets (rather than a pipe)
// keeps the test portable: Buffer::read_fd() uses readv() on POSIX and WSARecv()
// on Windows.
struct SocketPair {
  socket_t first = k_invalid_socket;
  socket_t second = k_invalid_socket;

  SocketPair() { cppkit::net::sockets::create_wakeup_pair(&first, &second); }

  ~SocketPair() {
    cppkit::net::sockets::close(first);
    cppkit::net::sockets::close(second);
  }

  SocketPair(const SocketPair&) = delete;
  SocketPair& operator=(const SocketPair&) = delete;
};

}  // namespace

TEST(Buffer, InitialState) {
  Buffer buffer;
  EXPECT_EQ(buffer.readable_bytes(), size_t{0});
  EXPECT_EQ(buffer.prependable_bytes(), Buffer::k_cheap_prepend);
  EXPECT_EQ(buffer.writable_bytes(), Buffer::k_initial_size);
}

TEST(Buffer, AppendAndRetrieve) {
  Buffer buffer;
  buffer.append("hello");
  EXPECT_EQ(buffer.readable_bytes(), size_t{5});
  EXPECT_EQ(buffer.view(), std::string_view("hello"));

  buffer.append(std::string_view(" world"));
  EXPECT_EQ(buffer.view(), std::string_view("hello world"));

  buffer.retrieve(6);
  EXPECT_EQ(buffer.view(), std::string_view("world"));

  buffer.retrieve_all();
  EXPECT_EQ(buffer.readable_bytes(), size_t{0});
  EXPECT_EQ(buffer.prependable_bytes(), Buffer::k_cheap_prepend);
}

TEST(Buffer, Prepend) {
  Buffer buffer;
  buffer.append("world");
  buffer.prepend("hello ", 6);
  EXPECT_EQ(buffer.view(), std::string_view("hello world"));
}

TEST(Buffer, GrowthAndCompaction) {
  Buffer buffer;
  const std::string large(4096, 'a');
  buffer.append(large);
  EXPECT_EQ(buffer.readable_bytes(), large.size());
  buffer.retrieve(4000);
  EXPECT_EQ(buffer.readable_bytes(), size_t{96});

  buffer.append(std::string(4096, 'b'));
  EXPECT_EQ(buffer.readable_bytes(), size_t{96 + 4096});
  EXPECT_EQ(buffer.view().substr(96, 4), std::string_view("bbbb"));

  const std::string all = buffer.retrieve_all_as_string();
  EXPECT_EQ(all.size(), size_t{96 + 4096});
  EXPECT_EQ(all.substr(0, 96), std::string(96, 'a'));
}

TEST(Buffer, FindEol) {
  Buffer buffer;
  buffer.append("abc\r\ndef");
  const char* crlf = buffer.find_crlf();
  EXPECT_TRUE(crlf != nullptr);
  EXPECT_EQ(crlf - buffer.peek(), ptrdiff_t{3});

  const char* eol = buffer.find_eol();
  EXPECT_TRUE(eol != nullptr);
  EXPECT_EQ(eol - buffer.peek(), ptrdiff_t{4});
}

TEST(Buffer, ReadFdSmall) {
  SocketPair pair;
  write_all(pair.second, "123456", 6);

  Buffer buffer;
  int saved_error = 0;
  const io_size n = buffer.read_fd(pair.first, &saved_error);
  EXPECT_EQ(n, io_size{6});
  EXPECT_EQ(saved_error, 0);
  EXPECT_EQ(buffer.view(), std::string_view("123456"));
}

TEST(Buffer, ReadFdLarge) {
  SocketPair pair;

  const std::string payload(5000, 'x');
  write_all(pair.second, payload.data(), payload.size());

  Buffer buffer;
  int saved_error = 0;
  const io_size n = buffer.read_fd(pair.first, &saved_error);
  EXPECT_EQ(n, io_size{5000});
  EXPECT_EQ(buffer.view(), std::string_view(payload));
}

TEST(Buffer, ReadFdClosedPeerReturnsZero) {
  SocketPair pair;
  cppkit::net::sockets::close(pair.second);
  pair.second = k_invalid_socket;

  Buffer buffer;
  int saved_error = 0;
  EXPECT_EQ(buffer.read_fd(pair.first, &saved_error), io_size{0});
  EXPECT_EQ(buffer.readable_bytes(), size_t{0});
}
