#include <cppkit/net/EPollPoller.h>

#ifdef __linux__

#include <cppkit/log/Logger.h>
#include <cppkit/net/Channel.h>

#include <poll.h>
#include <unistd.h>

#include <cassert>
#include <cerrno>
#include <cstring>
#include <system_error>

namespace cppkit::net {
namespace {

uint32_t to_epoll_events(int events) {
  uint32_t result = 0;
  if ((events & POLLIN) != 0) {
    result |= EPOLLIN;
  }
  if ((events & POLLPRI) != 0) {
    result |= EPOLLPRI;
  }
  if ((events & POLLOUT) != 0) {
    result |= EPOLLOUT;
  }
  return result;
}

int to_poll_events(uint32_t events) {
  int result = 0;
  if ((events & EPOLLIN) != 0) {
    result |= POLLIN;
  }
  if ((events & EPOLLPRI) != 0) {
    result |= POLLPRI;
  }
  if ((events & EPOLLOUT) != 0) {
    result |= POLLOUT;
  }
  if ((events & EPOLLERR) != 0) {
    result |= POLLERR;
  }
  if ((events & EPOLLHUP) != 0) {
    result |= POLLHUP;
  }
  return result;
}

const char* operation_name(int operation) {
  switch (operation) {
    case EPOLL_CTL_ADD:
      return "EPOLL_CTL_ADD";
    case EPOLL_CTL_MOD:
      return "EPOLL_CTL_MOD";
    case EPOLL_CTL_DEL:
      return "EPOLL_CTL_DEL";
    default:
      return "EPOLL_CTL_UNKNOWN";
  }
}

}  // namespace

EPollPoller::EPollPoller(EventLoop* loop)
    : Poller(loop), epollfd_(::epoll_create1(EPOLL_CLOEXEC)), events_(k_initial_event_list_size) {
  if (epollfd_ < 0) {
    throw std::system_error(errno, std::generic_category(), "epoll_create1");
  }
}

EPollPoller::~EPollPoller() {
  ::close(epollfd_);
}

int EPollPoller::poll(int timeout_ms, ChannelList* active_channels) {
  assert_in_loop_thread();
  const int num_events =
      ::epoll_wait(epollfd_, events_.data(), static_cast<int>(events_.size()), timeout_ms);
  const int saved_errno = errno;

  if (num_events > 0) {
    fill_active_channels(num_events, active_channels);
    if (static_cast<size_t>(num_events) == events_.size()) {
      events_.resize(events_.size() * 2);
    }
  } else if (num_events == 0) {
    // timeout
  } else if (saved_errno != EINTR) {
    errno = saved_errno;
    ::cppkit::log::syserr("EPollPoller::poll");
  }
  return num_events;
}

void EPollPoller::fill_active_channels(int num_events, ChannelList* active_channels) const {
  for (int i = 0; i < num_events; ++i) {
    auto* channel = static_cast<Channel*>(events_[i].data.ptr);
    channel->set_revents(to_poll_events(events_[i].events));
    active_channels->push_back(channel);
  }
}

void EPollPoller::update_channel(Channel* channel) {
  assert_in_loop_thread();
  const int index = channel->index();
  const int fd = channel->fd();

  if (index == Channel::k_new) {
    assert(channels_.find(fd) == channels_.end());
  } else {
    assert(channels_.find(fd) != channels_.end());
    assert(channels_[fd] == channel);
  }

  if (channel->is_none_event()) {
    if (index == Channel::k_added) {
      update(EPOLL_CTL_DEL, channel);
      channel->set_index(Channel::k_deleted);
    }
    return;
  }

  if (index == Channel::k_new || index == Channel::k_deleted) {
    if (index == Channel::k_new) {
      channels_[fd] = channel;
    }
    update(EPOLL_CTL_ADD, channel);
    channel->set_index(Channel::k_added);
  } else {
    update(EPOLL_CTL_MOD, channel);
  }
}

void EPollPoller::update(int operation, Channel* channel) {
  struct epoll_event event {};
  event.events = to_epoll_events(channel->events());
  event.data.ptr = channel;

  if (::epoll_ctl(epollfd_, operation, channel->fd(), &event) < 0) {
    const int saved_errno = errno;
    ::cppkit::log::syserr("{} fd={} events={}", operation_name(operation), channel->fd(),
                          channel->events_to_string());
    throw std::system_error(saved_errno, std::generic_category(), operation_name(operation));
  }
}

void EPollPoller::remove_channel(Channel* channel) {
  assert_in_loop_thread();
  const int fd = channel->fd();
  const auto it = channels_.find(fd);
  assert(it != channels_.end());
  assert(it->second == channel);

  if (channel->index() == Channel::k_added) {
    update(EPOLL_CTL_DEL, channel);
  }
  channels_.erase(it);
  channel->set_index(Channel::k_new);
}

}  // namespace cppkit::net

#endif  // __linux__
