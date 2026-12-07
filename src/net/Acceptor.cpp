#include <cppkit/net/Acceptor.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Channel.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/Socket.h>
#include <cppkit/net/SocketsOps.h>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace cppkit::net {

Acceptor::Acceptor(EventLoop* loop, const InetAddress& listen_address, bool reuse_port,
                   int backlog)
    : loop_(loop),
      accept_socket_(std::make_unique<Socket>(sockets::create_nonblocking(listen_address.family()))),
      accept_channel_(nullptr),
      local_address_() {
#ifndef _WIN32
  idle_socket_ = std::make_unique<Socket>(::open("/dev/null", O_RDONLY | O_CLOEXEC));
#endif
  sockets::set_reuse_addr(accept_socket_->fd(), true);
  if (reuse_port) {
    sockets::set_reuse_port(accept_socket_->fd(), true);
  }
  sockets::bind(accept_socket_->fd(), listen_address);
  sockets::listen(accept_socket_->fd(), backlog);
  local_address_ = sockets::get_local_addr(accept_socket_->fd());

  accept_channel_ = std::make_unique<Channel>(loop_, accept_socket_->fd());
  accept_channel_->set_read_callback([this](ReceiveTime) { handle_read(); });
}

Acceptor::~Acceptor() {
  if (listening_) {
    accept_channel_->disable_all();
    accept_channel_->remove();
  }
}

void Acceptor::listen() {
  loop_->assert_in_loop_thread();
  if (listening_ || stopped_) {
    return;
  }
  listening_ = true;
  accept_channel_->enable_reading();
}

void Acceptor::stop() {
  loop_->assert_in_loop_thread();
  if (stopped_) {
    return;
  }
  stopped_ = true;

  if (listening_) {
    listening_ = false;
    accept_channel_->disable_all();
    accept_channel_->remove();
  }
  accept_socket_.reset();
  idle_socket_.reset();
}

void Acceptor::handle_read() {
  loop_->assert_in_loop_thread();

  while (true) {
    InetAddress peer_address;
    const socket_t connfd = sockets::accept(accept_socket_->fd(), &peer_address);
    if (connfd != k_invalid_socket) {
      if (peer_address == local_address_) {
        // Reject a self-connection (source and destination are identical).
        sockets::close(connfd);
        continue;
      }
      if (new_connection_callback_) {
        new_connection_callback_(connfd, peer_address);
      } else {
        sockets::close(connfd);
      }
      continue;
    }

    const int error = sockets::last_error();
    if (sockets::is_would_block(error)) {
      break;
    }
    if (sockets::is_interrupted(error)) {
      continue;
    }
    if (sockets::is_out_of_files(error)) {
      ::cppkit::log::error("Acceptor::handle_read accept: out of file descriptors");
#ifndef _WIN32
      if (idle_socket_ && idle_socket_->valid()) {
        idle_socket_.reset();
        const socket_t fd = sockets::accept(accept_socket_->fd(), &peer_address);
        if (fd != k_invalid_socket) {
          sockets::close(fd);
        }
        idle_socket_ = std::make_unique<Socket>(::open("/dev/null", O_RDONLY | O_CLOEXEC));
      }
#endif
      break;
    }

    ::cppkit::log::error("Acceptor::handle_read accept: {}", sockets::error_message(error));
    break;
  }
}

}  // namespace cppkit::net