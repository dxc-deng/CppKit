#pragma once

#include <cppkit/net/Platform.h>

#include <cstddef>
#include <cstdint>
#include <system_error>

namespace cppkit::net {

class InetAddress;
class UnixAddress;

namespace sockets {

// Initializes Winsock on Windows. Safe to call repeatedly; no-op on POSIX.
void ensure_winsock();

// Last socket error (errno on POSIX, WSAGetLastError() on Windows).
int last_error() noexcept;

bool is_would_block(int error) noexcept;
bool is_interrupted(int error) noexcept;
bool is_in_progress(int error) noexcept;
bool is_out_of_files(int error) noexcept;
bool is_not_connected(int error) noexcept;
bool is_connection_reset(int error) noexcept;

std::error_code make_error_code(int error) noexcept;
const char* error_message(int error) noexcept;

// Portable code for "the peer reset the connection".
int connection_reset_error() noexcept;

// Creates a non-blocking TCP socket. Throws std::system_error.
socket_t create_nonblocking(int family);

// Creates a non-blocking UDP socket. Throws std::system_error.
socket_t create_udp_nonblocking(int family);

// Creates a non-blocking AF_UNIX stream socket.
socket_t create_unix_nonblocking();

// Creates a connected pair of non-blocking sockets used to wake an event loop
// from another thread. POSIX uses socketpair(); Windows uses a loopback TCP
// pair because Winsock has no socketpair().
void create_wakeup_pair(socket_t* read_end, socket_t* write_end);

void close(socket_t sockfd) noexcept;

void bind(socket_t sockfd, const InetAddress& address);
void bind(socket_t sockfd, const UnixAddress& address);
void listen(socket_t sockfd, int backlog = SOMAXCONN);

// Accepts one connection. Returns k_invalid_socket with last_error() set
// (is_would_block when the accept queue is empty).
socket_t accept(socket_t sockfd, InetAddress* peer_address);
socket_t accept(socket_t sockfd, UnixAddress* peer_address);

// Non-blocking connect. Returns 0 or -1; see is_in_progress().
int connect(socket_t sockfd, const InetAddress& address);
int connect(socket_t sockfd, const UnixAddress& address);

void shutdown_write(socket_t sockfd);

void set_reuse_addr(socket_t sockfd, bool on);
void set_reuse_port(socket_t sockfd, bool on);
void set_keep_alive(socket_t sockfd, bool on);
void set_tcp_no_delay(socket_t sockfd, bool on);
void set_send_buffer_size(socket_t sockfd, int size);
void set_broadcast(socket_t sockfd, bool on);

InetAddress get_local_addr(socket_t sockfd);
InetAddress get_peer_addr(socket_t sockfd);
UnixAddress get_unix_local_addr(socket_t sockfd);
UnixAddress get_unix_peer_addr(socket_t sockfd);

// send(2) with SIGPIPE suppressed where possible. Returns -1 with
// last_error() set on failure.
io_size write(socket_t sockfd, const void* data, size_t len);

// recv(2) with a portable signature.
io_size receive(socket_t sockfd, void* data, size_t len);

// Datagram send/receive.
io_size send_to(socket_t sockfd, const void* data, size_t len, const InetAddress& address);
io_size receive_from(socket_t sockfd, void* data, size_t len, InetAddress* peer_address);

}  // namespace sockets
}  // namespace cppkit::net
