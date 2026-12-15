#include <cppkit/net/Stream.h>

#include <cppkit/net/SocketsOps.h>

#include <chrono>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace cppkit::net {
namespace {

using Clock = std::chrono::steady_clock;

Result<void> wait_fd(socket_t fd, bool for_write, Clock::time_point deadline) {
  const bool infinite = deadline == Clock::time_point::max();
  for (;;) {
    fd_set readfds;
    fd_set writefds;
    FD_ZERO(&readfds);
    FD_ZERO(&writefds);
    if (for_write) {
      FD_SET(fd, &writefds);
    } else {
      FD_SET(fd, &readfds);
    }

    timeval timeout{};
    timeval* timeout_ptr = nullptr;
    if (!infinite) {
      const auto remaining = deadline - Clock::now();
      if (remaining <= Clock::duration::zero()) {
        return cppkit::fail(cppkit::errc::k_timeout, "stream operation timed out");
      }
      const auto milliseconds =
          std::chrono::duration_cast<std::chrono::milliseconds>(remaining);
      const auto micros =
          std::chrono::duration_cast<std::chrono::microseconds>(remaining) -
          milliseconds;
      timeout.tv_sec = static_cast<decltype(timeout.tv_sec)>(milliseconds.count() / 1000);
      timeout.tv_usec = static_cast<decltype(timeout.tv_usec)>(
          (milliseconds.count() % 1000) * 1000 + micros.count());
      timeout_ptr = &timeout;
    }

#ifdef _WIN32
    const int nfds = 0;
#else
    const int nfds = static_cast<int>(fd) + 1;
#endif
    const int ready = ::select(nfds, for_write ? nullptr : &readfds,
                               for_write ? &writefds : nullptr, nullptr,
                               timeout_ptr);
    if (ready > 0) {
      return cppkit::ok();
    }
    if (ready == 0) {
      return cppkit::fail(cppkit::errc::k_timeout, "stream operation timed out");
    }

    const int error = sockets::last_error();
    if (sockets::is_interrupted(error)) {
      continue;
    }
    return cppkit::fail(sockets::make_error_code(error), "stream select failed");
  }
}

template <class Address>
Result<void> connect_with_timeout(socket_t fd, const Address& address,
                                  std::chrono::milliseconds timeout) {
  const int rc = sockets::connect(fd, address);
  if (rc == 0) {
    return cppkit::ok();
  }

  const int error = sockets::last_error();
  if (!sockets::is_in_progress(error)) {
    return cppkit::fail(sockets::make_error_code(error), "stream connect failed");
  }

  const bool infinite = timeout.count() <= 0;
  const auto deadline = infinite ? Clock::time_point::max()
                                 : Clock::now() + timeout;
  auto waited = wait_fd(fd, true, deadline);
  if (!waited) {
    return std::unexpected(waited.error());
  }

  int socket_error = 0;
#ifdef _WIN32
  int length = static_cast<int>(sizeof(socket_error));
#else
  socklen_t length = sizeof(socket_error);
#endif
  if (::getsockopt(fd, SOL_SOCKET, SO_ERROR,
                   reinterpret_cast<char*>(&socket_error), &length) < 0) {
    return cppkit::fail(sockets::make_error_code(sockets::last_error()),
                        "stream connect getsockopt failed");
  }
  if (socket_error != 0) {
    return cppkit::fail(sockets::make_error_code(socket_error),
                        "stream connect failed");
  }
  return cppkit::ok();
}

}  // namespace

Stream::Stream(Socket socket, std::chrono::milliseconds timeout)
    : socket_(std::move(socket)), timeout_(timeout) {}

Result<void> Stream::wait(bool for_write, Clock::time_point deadline) {
  if (!socket_.valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "stream is closed");
  }
  return wait_fd(socket_.fd(), for_write, deadline);
}

Result<std::size_t> Stream::read(void* data, std::size_t size) {
  if (!socket_.valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "stream is closed");
  }
  if (size == 0) {
    return std::size_t{0};
  }

  const bool infinite = timeout_.count() <= 0;
  const auto deadline = infinite ? Clock::time_point::max()
                                 : Clock::now() + timeout_;
  for (;;) {
    const io_size n = sockets::receive(socket_.fd(), data, size);
    if (n > 0) {
      return static_cast<std::size_t>(n);
    }
    if (n == 0) {
      return std::size_t{0};
    }

    const int error = sockets::last_error();
    if (sockets::is_would_block(error) || sockets::is_interrupted(error)) {
      auto ready = wait(false, deadline);
      if (!ready) {
        return std::unexpected(ready.error());
      }
      continue;
    }
    return cppkit::fail(sockets::make_error_code(error), "stream read failed");
  }
}

Result<std::size_t> Stream::write(const void* data, std::size_t size) {
  if (!socket_.valid()) {
    return cppkit::fail(cppkit::errc::k_closed, "stream is closed");
  }
  if (size == 0) {
    return std::size_t{0};
  }

  const bool infinite = timeout_.count() <= 0;
  const auto deadline = infinite ? Clock::time_point::max()
                                 : Clock::now() + timeout_;
  for (;;) {
    const io_size n = sockets::write(socket_.fd(), data, size);
    if (n > 0) {
      return static_cast<std::size_t>(n);
    }
    if (n == 0) {
      return cppkit::fail(cppkit::errc::k_closed, "stream write returned zero");
    }

    const int error = sockets::last_error();
    if (sockets::is_would_block(error) || sockets::is_interrupted(error)) {
      auto ready = wait(true, deadline);
      if (!ready) {
        return std::unexpected(ready.error());
      }
      continue;
    }
    return cppkit::fail(sockets::make_error_code(error), "stream write failed");
  }
}

Result<void> Stream::wait_readable(std::chrono::milliseconds timeout) {
  const bool infinite = timeout.count() <= 0;
  return wait(false, infinite ? Clock::time_point::max()
                              : Clock::now() + timeout);
}

Result<void> Stream::wait_writable(std::chrono::milliseconds timeout) {
  const bool infinite = timeout.count() <= 0;
  return wait(true, infinite ? Clock::time_point::max()
                             : Clock::now() + timeout);
}

Status Stream::write_all(std::string_view data) {
  std::size_t offset = 0;
  while (offset < data.size()) {
    auto written = write(data.data() + offset, data.size() - offset);
    if (!written) {
      return std::unexpected(written.error());
    }
    if (*written == 0) {
      return cppkit::fail(cppkit::errc::k_closed, "stream write made no progress");
    }
    offset += *written;
  }
  return cppkit::ok();
}

void Stream::close() noexcept {
  socket_ = Socket(k_invalid_socket);
}

Result<TcpStream> TcpStream::connect(const InetAddress& address,
                                     std::chrono::milliseconds timeout) {
  Socket socket(sockets::create_nonblocking(address.family()));
  auto connected = connect_with_timeout(socket.fd(), address, timeout);
  if (!connected) {
    return std::unexpected(connected.error());
  }
  return TcpStream(std::move(socket), timeout);
}

Result<UnixStream> UnixStream::connect(const UnixAddress& address,
                                       std::chrono::milliseconds timeout) {
  Socket socket(sockets::create_unix_nonblocking());
  auto connected = connect_with_timeout(socket.fd(), address, timeout);
  if (!connected) {
    return std::unexpected(connected.error());
  }
  return UnixStream(std::move(socket), timeout);
}

coro::Task<std::size_t> CoroConnectionStream::read(Buffer& buffer) {
  if (!connection_) {
    throw std::runtime_error("CoroConnectionStream has no connection");
  }
  co_return co_await connection_->read(buffer);
}

coro::Task<void> CoroConnectionStream::write(std::string_view data) {
  if (!connection_) {
    throw std::runtime_error("CoroConnectionStream has no connection");
  }
  co_await connection_->write(data);
}

void CoroConnectionStream::close() {
  if (connection_) {
    connection_->force_close();
  }
}

bool CoroConnectionStream::closed() const noexcept {
  return !connection_ || connection_->closed();
}

}  // namespace cppkit::net
