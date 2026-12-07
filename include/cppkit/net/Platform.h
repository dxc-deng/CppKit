#pragma once

// Socket platform layer. Include this header instead of the platform socket
// headers so the same sources can be built against POSIX sockets and Winsock.

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
// fd_set is a fixed-size array on Windows; raise its limit before winsock2.h.
#ifndef FD_SETSIZE
#define FD_SETSIZE 1024
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <cstddef>

namespace cppkit::net {

#ifdef _WIN32
using socket_t = SOCKET;
inline constexpr socket_t k_invalid_socket = INVALID_SOCKET;
#else
using socket_t = int;
inline constexpr socket_t k_invalid_socket = -1;
#endif

// Result type of socket read/write operations (ssize_t on POSIX).
using io_size = std::ptrdiff_t;

}  // namespace cppkit::net
