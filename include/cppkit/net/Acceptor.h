#pragma once

#include <cppkit/net/InetAddress.h>
#include <cppkit/net/Platform.h>

#include <functional>
#include <memory>

namespace cppkit::net {

class Channel;
class EventLoop;
class Socket;

// Owns a listening socket and accepts new connections in the base loop.
class Acceptor {
 public:
  Acceptor(const Acceptor&) = delete;
  Acceptor& operator=(const Acceptor&) = delete;
  Acceptor(Acceptor&&) = delete;
  Acceptor& operator=(Acceptor&&) = delete;

 public:
  using NewConnectionCallback =
      std::function<void(socket_t sockfd, const InetAddress& peer_address)>;

  Acceptor(EventLoop* loop, const InetAddress& listen_address, bool reuse_port = false,
           int backlog = SOMAXCONN);
  ~Acceptor();

  void set_new_connection_callback(NewConnectionCallback callback) {
    new_connection_callback_ = std::move(callback);
  }

  // Starts watching for readable events. Must be called in the loop thread.
  void listen();

  // Stops accepting new connections and releases the listening socket. Must be
  // called in the loop thread. The acceptor cannot be restarted afterwards.
  void stop();

  bool listening() const noexcept { return listening_; }
  const InetAddress& listen_address() const noexcept { return local_address_; }

 private:
  void handle_read();

  EventLoop* loop_;
  std::unique_ptr<Socket> accept_socket_;
  std::unique_ptr<Channel> accept_channel_;
  NewConnectionCallback new_connection_callback_;
  InetAddress local_address_;
  std::unique_ptr<Socket> idle_socket_;
  bool listening_ = false;
  bool stopped_ = false;
};

}  // namespace cppkit::net