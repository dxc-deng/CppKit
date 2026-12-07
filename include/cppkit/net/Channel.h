#pragma once

#include <cppkit/net/Callbacks.h>
#include <cppkit/net/Platform.h>

#include <functional>
#include <memory>
#include <string>

namespace cppkit::net {

class EventLoop;

// A selectable file descriptor together with its event mask and callbacks.
// Channel does not own the fd. All registration operations must run in the
// owning EventLoop's thread.
class Channel {
 public:
  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;
  Channel(Channel&&) = delete;
  Channel& operator=(Channel&&) = delete;

 public:
  static constexpr int k_none_event = 0;
  static constexpr int k_read_event = POLLIN | POLLPRI;
  static constexpr int k_write_event = POLLOUT;

  // Registration state used by Poller implementations.
  static constexpr int k_new = -1;
  static constexpr int k_added = 1;
  static constexpr int k_deleted = 2;

  using EventCallback = std::move_only_function<void()>;
  using ReadEventCallback = std::move_only_function<void(ReceiveTime)>;

  Channel(EventLoop* loop, socket_t fd);
  ~Channel();

  void handle_event(ReceiveTime receive_time);

  void set_read_callback(ReadEventCallback callback) { read_callback_ = std::move(callback); }
  void set_write_callback(EventCallback callback) { write_callback_ = std::move(callback); }
  void set_close_callback(EventCallback callback) { close_callback_ = std::move(callback); }
  void set_error_callback(EventCallback callback) { error_callback_ = std::move(callback); }

  // Keeps the owner of this channel alive for the duration of event dispatch.
  void tie(const std::shared_ptr<void>& owner);

  socket_t fd() const noexcept { return fd_; }
  int events() const noexcept { return events_; }
  void set_revents(int revents) noexcept { revents_ = revents; }
  bool is_none_event() const noexcept { return events_ == k_none_event; }

  void enable_reading();
  void disable_reading();
  void enable_writing();
  void disable_writing();
  void disable_all();

  bool is_writing() const noexcept { return (events_ & k_write_event) != 0; }
  bool is_reading() const noexcept { return (events_ & k_read_event) != 0; }

  int index() const noexcept { return index_; }
  void set_index(int index) noexcept { index_ = index; }

  void remove();

  EventLoop* owner_loop() const noexcept { return loop_; }

  std::string events_to_string() const;

 private:
  void update();
  void handle_event_with_guard(ReceiveTime receive_time);
  static std::string events_to_string(socket_t fd, int events);

  EventLoop* loop_;
  const socket_t fd_;
  int events_ = k_none_event;
  int revents_ = 0;
  int index_ = k_new;
  bool tied_ = false;
  bool event_handling_ = false;
  std::weak_ptr<void> tie_;
  ReadEventCallback read_callback_;
  EventCallback write_callback_;
  EventCallback close_callback_;
  EventCallback error_callback_;
};

}  // namespace cppkit::net