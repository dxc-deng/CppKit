#pragma once

#include <cppkit/net/Platform.h>

#include <memory>
#include <unordered_map>
#include <vector>

namespace cppkit::net {

class Channel;
class EventLoop;

// Platform independent polling interface. EPollPoller is the Linux default;
// SelectPoller is the portable backend used on other platforms and for
// validating the abstraction. Additional backends (kqueue/IOCP) can be added
// without touching EventLoop.
class Poller {
 public:
  Poller(const Poller&) = delete;
  Poller& operator=(const Poller&) = delete;
  Poller(Poller&&) = delete;
  Poller& operator=(Poller&&) = delete;

 public:
  using ChannelList = std::vector<Channel*>;

  explicit Poller(EventLoop* loop);
  virtual ~Poller() = default;

  // Waits for events. timeout_ms < 0 means wait indefinitely. Appends active
  // channels to active_channels and returns the number of active channels.
  virtual int poll(int timeout_ms, ChannelList* active_channels) = 0;

  virtual void update_channel(Channel* channel) = 0;
  virtual void remove_channel(Channel* channel) = 0;

  bool has_channel(Channel* channel) const;

  static std::unique_ptr<Poller> new_default_poller(EventLoop* loop);

  // Name of the backend selected at build time ("epoll" or "select").
  static const char* backend_name() noexcept;

 protected:
  using ChannelMap = std::unordered_map<socket_t, Channel*>;

  void assert_in_loop_thread() const;

  ChannelMap channels_;

 private:
  EventLoop* owner_loop_;
};

}  // namespace cppkit::net