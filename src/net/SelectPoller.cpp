#include <cppkit/net/SelectPoller.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/Channel.h>
#include <cppkit/net/SocketsOps.h>

#include <cassert>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace cppkit::net {
namespace {

timeval make_timeval(int timeout_ms) {
  timeval value{};
  value.tv_sec = timeout_ms / 1000;
  value.tv_usec = (timeout_ms % 1000) * 1000;
  return value;
}

}  // namespace

SelectPoller::SelectPoller(EventLoop* loop) : Poller(loop) {}

int SelectPoller::poll(int timeout_ms, ChannelList* active_channels) {
  assert_in_loop_thread();

  fd_set readfds;
  fd_set writefds;
  fd_set exceptfds;
  FD_ZERO(&readfds);
  FD_ZERO(&writefds);
  FD_ZERO(&exceptfds);

#ifndef _WIN32
  socket_t max_fd = k_invalid_socket;
#endif
  bool has_sockets = false;
  std::size_t socket_count = 0;

  for (const auto& [fd, channel] : channels_) {
    if (channel->is_none_event()) {
      continue;
    }
#ifdef _WIN32
    // Winsock fd_set stores handles by value, so the numeric SOCKET value does
    // not matter; only the number of entries is limited by FD_SETSIZE.
    if (socket_count >= static_cast<std::size_t>(FD_SETSIZE)) {
      throw std::out_of_range("SelectPoller: more than FD_SETSIZE sockets");
    }
#else
    // POSIX select() uses fd as a bit index.
    if (fd >= static_cast<socket_t>(FD_SETSIZE)) {
      throw std::out_of_range("SelectPoller: socket descriptor >= FD_SETSIZE");
    }
#endif
    if (channel->is_reading()) {
      FD_SET(fd, &readfds);
    }
    if (channel->is_writing()) {
      FD_SET(fd, &writefds);
    }
    FD_SET(fd, &exceptfds);
    has_sockets = true;
    ++socket_count;
#ifndef _WIN32
    if (fd > max_fd) {
      max_fd = fd;
    }
#endif
  }

  // select() rejects an empty socket set on some platforms. The event loop
  // always has a wakeup channel, so this mainly protects direct users.
  if (!has_sockets) {
    if (timeout_ms > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
    }
    return 0;
  }

  timeval timeout{};
  timeval* timeout_ptr = nullptr;
  if (timeout_ms >= 0) {
    timeout = make_timeval(timeout_ms);
    timeout_ptr = &timeout;
  }
#ifdef _WIN32
  const int max_fd_plus_one = 0;  // ignored by Winsock
#else
  const int max_fd_plus_one = static_cast<int>(max_fd) + 1;
#endif

  const int ready = ::select(max_fd_plus_one, &readfds, &writefds, &exceptfds, timeout_ptr);
  if (ready < 0) {
    const int error = sockets::last_error();
    if (!sockets::is_interrupted(error)) {
      ::cppkit::log::error("SelectPoller::poll: {}", sockets::error_message(error));
    }
    return 0;
  }
  if (ready == 0) {
    return 0;
  }

  for (const auto& [fd, channel] : channels_) {
    if (channel->is_none_event()) {
      continue;
    }
    int revents = 0;
    if (FD_ISSET(fd, &readfds)) {
      revents |= POLLIN | POLLPRI;
    }
    if (FD_ISSET(fd, &writefds)) {
      revents |= POLLOUT;
    }
    if (FD_ISSET(fd, &exceptfds)) {
      revents |= POLLERR;
    }
    if (revents != 0) {
      channel->set_revents(revents);
      active_channels->push_back(channel);
    }
  }

  return static_cast<int>(active_channels->size());
}

void SelectPoller::update_channel(Channel* channel) {
  assert_in_loop_thread();
  const socket_t fd = channel->fd();
  const int index = channel->index();

  if (channel->is_none_event()) {
    if (index == Channel::k_added) {
      channel->set_index(Channel::k_deleted);
    }
    return;
  }

#ifndef _WIN32
  if (fd >= static_cast<socket_t>(FD_SETSIZE)) {
    throw std::out_of_range("SelectPoller: socket descriptor >= FD_SETSIZE");
  }
#endif

  if (index == Channel::k_new) {
    assert(channels_.find(fd) == channels_.end());
    channels_[fd] = channel;
  } else {
    assert(channels_.find(fd) != channels_.end());
    assert(channels_[fd] == channel);
  }
  channel->set_index(Channel::k_added);
}

void SelectPoller::remove_channel(Channel* channel) {
  assert_in_loop_thread();
  const socket_t fd = channel->fd();
  const auto it = channels_.find(fd);
  assert(it != channels_.end());
  assert(it->second == channel);
  channels_.erase(it);
  channel->set_index(Channel::k_new);
}

}  // namespace cppkit::net
