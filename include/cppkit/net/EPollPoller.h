#pragma once

#ifdef __linux__

#include <cppkit/net/Poller.h>

#include <sys/epoll.h>

#include <vector>

namespace cppkit::net {

// Level-triggered epoll based poller.
class EPollPoller : public Poller {
 public:
  explicit EPollPoller(EventLoop* loop);
  ~EPollPoller() override;

  int poll(int timeout_ms, ChannelList* active_channels) override;
  void update_channel(Channel* channel) override;
  void remove_channel(Channel* channel) override;

 private:
  static constexpr int k_initial_event_list_size = 16;

  void fill_active_channels(int num_events, ChannelList* active_channels) const;
  void update(int operation, Channel* channel);

  int epollfd_;
  std::vector<struct epoll_event> events_;
};

}  // namespace cppkit::net

#endif  // __linux__
