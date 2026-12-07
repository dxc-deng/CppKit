#include <cppkit/net/Poller.h>

#include <cppkit/net/Channel.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/SelectPoller.h>

#ifdef __linux__
#include <cppkit/net/EPollPoller.h>
#endif

namespace cppkit::net {

Poller::Poller(EventLoop* loop) : owner_loop_(loop) {}

bool Poller::has_channel(Channel* channel) const {
  const auto it = channels_.find(channel->fd());
  return it != channels_.end() && it->second == channel;
}

void Poller::assert_in_loop_thread() const {
  owner_loop_->assert_in_loop_thread();
}

std::unique_ptr<Poller> Poller::new_default_poller(EventLoop* loop) {
#if defined(CPPKIT_NET_POLLER_SELECT) || !defined(__linux__)
  return std::make_unique<SelectPoller>(loop);
#else
  return std::make_unique<EPollPoller>(loop);
#endif
}

const char* Poller::backend_name() noexcept {
#if defined(CPPKIT_NET_POLLER_SELECT) || !defined(__linux__)
  return "select";
#else
  return "epoll";
#endif
}

}  // namespace cppkit::net
