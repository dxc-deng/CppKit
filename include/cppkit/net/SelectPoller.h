#pragma once

#include <cppkit/net/Poller.h>

namespace cppkit::net {

// Portable poller based on select(2) / Winsock select.
//
// Unlike EPollPoller this backend is available on every supported platform. It
// is limited to FD_SETSIZE descriptors and scans the registered set on every
// wait, so it targets portability and small/medium concurrency rather than
// high-performance networking.
class SelectPoller : public Poller {
 public:
  explicit SelectPoller(EventLoop* loop);

  int poll(int timeout_ms, ChannelList* active_channels) override;
  void update_channel(Channel* channel) override;
  void remove_channel(Channel* channel) override;
};

}  // namespace cppkit::net
