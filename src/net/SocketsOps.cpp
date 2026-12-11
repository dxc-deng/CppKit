#include <cppkit/net/SocketsOps.h>

#include <cppkit/net/InetAddress.h>
#include <cppkit/net/UnixAddress.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <system_error>

#ifndef _WIN32
#include <fcntl.h>
#include <netinet/tcp.h>
#endif

namespace cppkit::net::sockets {
namespace {

#ifdef _WIN32
std::once_flag g_winsock_once;
int g_winsock_result = 0;

void ensure_winsock_impl() {
  std::call_once(g_winsock_once, [] {
    WSADATA data{};
    g_winsock_result = ::WSAStartup(MAKEWORD(2, 2), &data);
  });
  if (g_winsock_result != 0) {
    throw std::system_error(g_winsock_result, std::system_category(), "WSAStartup");
  }
}
#endif

[[noreturn]] void throw_system_error(const char* context) {
  const int error = last_error();
  throw std::system_error(make_error_code(error), context);
}

void set_nonblocking(socket_t sockfd) {
#ifdef _WIN32
  u_long mode = 1;
  if (::ioctlsocket(sockfd, FIONBIO, &mode) == SOCKET_ERROR) {
    throw_system_error("ioctlsocket(FIONBIO)");
  }
#else
  const int flags = ::fcntl(sockfd, F_GETFL, 0);
  if (flags < 0 || ::fcntl(sockfd, F_SETFL, flags | O_NONBLOCK) < 0) {
    throw_system_error("fcntl(O_NONBLOCK)");
  }
#endif
}

#ifndef _WIN32
void set_close_on_exec(socket_t sockfd) {
  const int flags = ::fcntl(sockfd, F_GETFD, 0);
  if (flags >= 0) {
    (void)::fcntl(sockfd, F_SETFD, flags | FD_CLOEXEC);
  }
}
#endif

void set_int_option(socket_t sockfd, int level, int option, int value, const char* context) {
  if (::setsockopt(sockfd, level, option, reinterpret_cast<const char*>(&value),
                   static_cast<socklen_t>(sizeof(value))) < 0) {
    throw_system_error(context);
  }
}

}  // namespace

void ensure_winsock() {
#ifdef _WIN32
  ensure_winsock_impl();
#endif
}

int last_error() noexcept {
#ifdef _WIN32
  return ::WSAGetLastError();
#else
  return errno;
#endif
}

bool is_would_block(int error) noexcept {
#ifdef _WIN32
  return error == WSAEWOULDBLOCK;
#else
  return error == EAGAIN || error == EWOULDBLOCK;
#endif
}

bool is_interrupted(int error) noexcept {
#ifdef _WIN32
  return error == WSAEINTR;
#else
  return error == EINTR;
#endif
}

bool is_in_progress(int error) noexcept {
#ifdef _WIN32
  return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS || error == WSAEALREADY;
#else
  return error == EINPROGRESS;
#endif
}

bool is_out_of_files(int error) noexcept {
#ifdef _WIN32
  return error == WSAEMFILE;
#else
  return error == EMFILE || error == ENFILE;
#endif
}

bool is_not_connected(int error) noexcept {
#ifdef _WIN32
  return error == WSAENOTCONN;
#else
  return error == ENOTCONN;
#endif
}

bool is_connection_reset(int error) noexcept {
#ifdef _WIN32
  return error == WSAECONNRESET || error == WSAECONNABORTED;
#else
  return error == ECONNRESET || error == EPIPE;
#endif
}

int connection_reset_error() noexcept {
#ifdef _WIN32
  return WSAECONNRESET;
#else
  return ECONNRESET;
#endif
}

std::error_code make_error_code(int error) noexcept {
#ifdef _WIN32
  return {error, std::system_category()};
#else
  return {error, std::generic_category()};
#endif
}

const char* error_message(int error) noexcept {
  thread_local char buffer[256];
#ifdef _WIN32
  (void)std::snprintf(buffer, sizeof(buffer), "WSA error %d", error);
#else
  (void)std::snprintf(buffer, sizeof(buffer), "%s", std::strerror(error));
#endif
  return buffer;
}

socket_t create_nonblocking(int family) {
  ensure_winsock();
#ifdef _WIN32
  const socket_t sockfd = ::socket(family, SOCK_STREAM, IPPROTO_TCP);
#else
  const socket_t sockfd = ::socket(family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
#endif
  if (sockfd == k_invalid_socket) {
    throw_system_error("socket");
  }
#ifdef _WIN32
  try {
    set_nonblocking(sockfd);
  } catch (...) {
    close(sockfd);
    throw;
  }
#else
  set_close_on_exec(sockfd);
#endif
  return sockfd;
}

socket_t create_udp_nonblocking(int family) {
  ensure_winsock();
#ifdef _WIN32
  const socket_t sockfd = ::socket(family, SOCK_DGRAM, IPPROTO_UDP);
#else
  const socket_t sockfd = ::socket(family, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
#endif
  if (sockfd == k_invalid_socket) {
    throw_system_error("socket");
  }
#ifdef _WIN32
  try {
    set_nonblocking(sockfd);
  } catch (...) {
    close(sockfd);
    throw;
  }
#else
  set_close_on_exec(sockfd);
#endif
  return sockfd;
}

socket_t create_unix_nonblocking() {
  ensure_winsock();
#ifdef _WIN32
  const socket_t sockfd = ::socket(AF_UNIX, SOCK_STREAM, 0);
#else
  const socket_t sockfd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
#endif
  if (sockfd == k_invalid_socket) {
    throw_system_error("socket");
  }
#ifdef _WIN32
  try {
    set_nonblocking(sockfd);
  } catch (...) {
    close(sockfd);
    throw;
  }
#else
  set_close_on_exec(sockfd);
#endif
  return sockfd;
}

void create_wakeup_pair(socket_t* read_end, socket_t* write_end) {
  ensure_winsock();
  *read_end = k_invalid_socket;
  *write_end = k_invalid_socket;

#ifdef _WIN32
  const socket_t listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == k_invalid_socket) {
    throw_system_error("socket(wakeup listener)");
  }

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0;

  if (::bind(listener, reinterpret_cast<const sockaddr*>(&address),
             static_cast<int>(sizeof(address))) == SOCKET_ERROR) {
    const int error = last_error();
    close(listener);
    throw std::system_error(make_error_code(error), "bind(wakeup listener)");
  }
  if (::listen(listener, 1) == SOCKET_ERROR) {
    const int error = last_error();
    close(listener);
    throw std::system_error(make_error_code(error), "listen(wakeup listener)");
  }

  int length = static_cast<int>(sizeof(address));
  if (::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == SOCKET_ERROR) {
    const int error = last_error();
    close(listener);
    throw std::system_error(make_error_code(error), "getsockname(wakeup listener)");
  }

  const socket_t client = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (client == k_invalid_socket) {
    const int error = last_error();
    close(listener);
    throw std::system_error(make_error_code(error), "socket(wakeup client)");
  }
  if (::connect(client, reinterpret_cast<const sockaddr*>(&address),
                static_cast<int>(sizeof(address))) == SOCKET_ERROR) {
    const int error = last_error();
    close(client);
    close(listener);
    throw std::system_error(make_error_code(error), "connect(wakeup client)");
  }

  const socket_t server = ::accept(listener, nullptr, nullptr);
  if (server == k_invalid_socket) {
    const int error = last_error();
    close(client);
    close(listener);
    throw std::system_error(make_error_code(error), "accept(wakeup pair)");
  }
  close(listener);

  try {
    set_nonblocking(server);
    set_nonblocking(client);
  } catch (...) {
    close(server);
    close(client);
    throw;
  }

  *read_end = server;
  *write_end = client;
#else
  int fds[2] = {-1, -1};
  if (::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) < 0) {
    throw_system_error("socketpair");
  }
  try {
    set_nonblocking(fds[0]);
    set_nonblocking(fds[1]);
  } catch (...) {
    ::close(fds[0]);
    ::close(fds[1]);
    throw;
  }
  set_close_on_exec(fds[0]);
  set_close_on_exec(fds[1]);
  *read_end = fds[0];
  *write_end = fds[1];
#endif
}

void close(socket_t sockfd) noexcept {
  if (sockfd == k_invalid_socket) {
    return;
  }
#ifdef _WIN32
  (void)::closesocket(sockfd);
#else
  (void)::close(sockfd);
#endif
}

void bind(socket_t sockfd, const InetAddress& address) {
  if (::bind(sockfd, address.get_sock_addr(), address.length()) < 0) {
    throw_system_error("bind");
  }
}

void bind(socket_t sockfd, const UnixAddress& address) {
  if (::bind(sockfd, address.get_sock_addr(), address.length()) < 0) {
    throw_system_error("bind(AF_UNIX)");
  }
}

void listen(socket_t sockfd, int backlog) {
  if (::listen(sockfd, backlog) < 0) {
    throw_system_error("listen");
  }
}

socket_t accept(socket_t sockfd, InetAddress* peer_address) {
  sockaddr_storage address{};
  socklen_t length = static_cast<socklen_t>(sizeof(address));

#ifdef _WIN32
  const socket_t connfd = ::accept(sockfd, reinterpret_cast<sockaddr*>(&address), &length);
#else
  const socket_t connfd =
      ::accept4(sockfd, reinterpret_cast<sockaddr*>(&address), &length,
                SOCK_NONBLOCK | SOCK_CLOEXEC);
#endif
  if (connfd == k_invalid_socket) {
    return k_invalid_socket;
  }

#ifdef _WIN32
  try {
    set_nonblocking(connfd);
  } catch (...) {
    close(connfd);
    throw;
  }
#endif
  *peer_address =
      InetAddress(reinterpret_cast<const sockaddr*>(&address), length);
  return connfd;
}

int connect(socket_t sockfd, const InetAddress& address) {
  return ::connect(sockfd, address.get_sock_addr(), address.length());
}

int connect(socket_t sockfd, const UnixAddress& address) {
  return ::connect(sockfd, address.get_sock_addr(), address.length());
}

socket_t accept(socket_t sockfd, UnixAddress* peer_address) {
  sockaddr_un address{};
  socklen_t length = static_cast<socklen_t>(sizeof(address));

#ifdef _WIN32
  const socket_t connfd = ::accept(sockfd, reinterpret_cast<sockaddr*>(&address), &length);
#else
  const socket_t connfd = ::accept4(sockfd, reinterpret_cast<sockaddr*>(&address), &length,
                                    SOCK_NONBLOCK | SOCK_CLOEXEC);
#endif
  if (connfd == k_invalid_socket) {
    return k_invalid_socket;
  }
#ifdef _WIN32
  try {
    set_nonblocking(connfd);
  } catch (...) {
    close(connfd);
    throw;
  }
#endif
  if (peer_address != nullptr) {
    *peer_address = UnixAddress(reinterpret_cast<const sockaddr*>(&address), length);
  }
  return connfd;
}

void shutdown_write(socket_t sockfd) {
#ifdef _WIN32
  constexpr int how = SD_SEND;
#else
  constexpr int how = SHUT_WR;
#endif
  if (::shutdown(sockfd, how) < 0 && !is_not_connected(last_error())) {
    throw_system_error("shutdown(SHUT_WR)");
  }
}

void set_reuse_addr(socket_t sockfd, bool on) {
  set_int_option(sockfd, SOL_SOCKET, SO_REUSEADDR, on ? 1 : 0, "setsockopt(SO_REUSEADDR)");
}

void set_reuse_port(socket_t sockfd, bool on) {
#ifdef SO_REUSEPORT
  set_int_option(sockfd, SOL_SOCKET, SO_REUSEPORT, on ? 1 : 0, "setsockopt(SO_REUSEPORT)");
#else
  (void)sockfd;
  (void)on;
#endif
}

void set_keep_alive(socket_t sockfd, bool on) {
  set_int_option(sockfd, SOL_SOCKET, SO_KEEPALIVE, on ? 1 : 0, "setsockopt(SO_KEEPALIVE)");
}

void set_tcp_no_delay(socket_t sockfd, bool on) {
  set_int_option(sockfd, IPPROTO_TCP, TCP_NODELAY, on ? 1 : 0, "setsockopt(TCP_NODELAY)");
}

void set_send_buffer_size(socket_t sockfd, int size) {
  set_int_option(sockfd, SOL_SOCKET, SO_SNDBUF, size, "setsockopt(SO_SNDBUF)");
}

void set_broadcast(socket_t sockfd, bool on) {
  set_int_option(sockfd, SOL_SOCKET, SO_BROADCAST, on ? 1 : 0, "setsockopt(SO_BROADCAST)");
}

InetAddress get_local_addr(socket_t sockfd) {
  sockaddr_storage address{};
  socklen_t length = static_cast<socklen_t>(sizeof(address));
  if (::getsockname(sockfd, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
    throw_system_error("getsockname");
  }
  return InetAddress(reinterpret_cast<const sockaddr*>(&address), length);
}

InetAddress get_peer_addr(socket_t sockfd) {
  sockaddr_storage address{};
  socklen_t length = static_cast<socklen_t>(sizeof(address));
  if (::getpeername(sockfd, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
    throw_system_error("getpeername");
  }
  return InetAddress(reinterpret_cast<const sockaddr*>(&address), length);
}

UnixAddress get_unix_local_addr(socket_t sockfd) {
  sockaddr_un address{};
  socklen_t length = static_cast<socklen_t>(sizeof(address));
  if (::getsockname(sockfd, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
    throw_system_error("getsockname(AF_UNIX)");
  }
  return UnixAddress(reinterpret_cast<const sockaddr*>(&address), length);
}

UnixAddress get_unix_peer_addr(socket_t sockfd) {
  sockaddr_un address{};
  socklen_t length = static_cast<socklen_t>(sizeof(address));
  if (::getpeername(sockfd, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
    throw_system_error("getpeername(AF_UNIX)");
  }
  return UnixAddress(reinterpret_cast<const sockaddr*>(&address), length);
}

io_size write(socket_t sockfd, const void* data, size_t len) {
#ifdef _WIN32
  return ::send(sockfd, static_cast<const char*>(data), static_cast<int>(len), 0);
#else
#ifdef MSG_NOSIGNAL
  constexpr int flags = MSG_NOSIGNAL;
#else
  constexpr int flags = 0;
#endif
  return ::send(sockfd, data, len, flags);
#endif
}

io_size receive(socket_t sockfd, void* data, size_t len) {
#ifdef _WIN32
  return ::recv(sockfd, static_cast<char*>(data), static_cast<int>(len), 0);
#else
  return ::recv(sockfd, data, len, 0);
#endif
}

io_size send_to(socket_t sockfd, const void* data, size_t len, const InetAddress& address) {
#ifdef _WIN32
  return ::sendto(sockfd, static_cast<const char*>(data), static_cast<int>(len), 0,
                  address.get_sock_addr(), address.length());
#else
  return ::sendto(sockfd, data, len, 0, address.get_sock_addr(), address.length());
#endif
}

io_size receive_from(socket_t sockfd, void* data, size_t len, InetAddress* peer_address) {
  sockaddr_storage address{};
  socklen_t length = static_cast<socklen_t>(sizeof(address));

#ifdef _WIN32
  const int received = ::recvfrom(sockfd, static_cast<char*>(data), static_cast<int>(len), 0,
                                  reinterpret_cast<sockaddr*>(&address), &length);
#else
  const io_size received =
      ::recvfrom(sockfd, data, len, 0, reinterpret_cast<sockaddr*>(&address), &length);
#endif
  if (received >= 0 && peer_address != nullptr) {
    *peer_address = InetAddress(reinterpret_cast<const sockaddr*>(&address), length);
  }
  return received;
}

}  // namespace cppkit::net::sockets
