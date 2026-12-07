#include <cppkit/net/Channel.h>

#include <cppkit/log/Logger.h>
#include <cppkit/net/EventLoop.h>

#include <cassert>
#include <sstream>
#include <vector>

namespace cppkit::net {
namespace {

struct EventHandlingGuard {
  bool& flag;
  explicit EventHandlingGuard(bool& value) : flag(value) { flag = true; }
  ~EventHandlingGuard() { flag = false; }
};

}  // namespace

Channel::Channel(EventLoop* loop, socket_t fd) : loop_(loop), fd_(fd) {}

Channel::~Channel() {
  assert(!event_handling_);
  if (index_ == k_added) {
    ::cppkit::log::warn("Channel destroyed while still registered with its poller, fd={}", fd_);
  }
}

void Channel::tie(const std::shared_ptr<void>& owner) {
  tie_ = owner;
  tied_ = true;
}

void Channel::handle_event(ReceiveTime receive_time) {
  if (tied_) {
    std::shared_ptr<void> guard = tie_.lock();
    if (guard) {
      handle_event_with_guard(receive_time);
    }
  } else {
    handle_event_with_guard(receive_time);
  }
}

void Channel::handle_event_with_guard(ReceiveTime receive_time) {
  EventHandlingGuard guard(event_handling_);

  if ((revents_ & POLLHUP) != 0 && (revents_ & POLLIN) == 0) {
    if (close_callback_) {
      close_callback_();
    }
  }

  if ((revents_ & POLLNVAL) != 0) {
    ::cppkit::log::warn("Channel::handle_event() POLLNVAL, fd={}", fd_);
  }

  if ((revents_ & (POLLERR | POLLNVAL)) != 0) {
    if (error_callback_) {
      error_callback_();
    }
  }

  if ((revents_ & (POLLIN | POLLPRI)) != 0) {
    if (read_callback_) {
      read_callback_(receive_time);
    }
  }

  if ((revents_ & POLLOUT) != 0) {
    if (write_callback_) {
      write_callback_();
    }
  }
}

void Channel::enable_reading() {
  if ((events_ & k_read_event) != 0) {
    return;
  }
  events_ |= k_read_event;
  update();
}

void Channel::disable_reading() {
  if ((events_ & k_read_event) == 0) {
    return;
  }
  events_ &= ~k_read_event;
  update();
}

void Channel::enable_writing() {
  if ((events_ & k_write_event) != 0) {
    return;
  }
  events_ |= k_write_event;
  update();
}

void Channel::disable_writing() {
  if ((events_ & k_write_event) == 0) {
    return;
  }
  events_ &= ~k_write_event;
  update();
}

void Channel::disable_all() {
  if (events_ == k_none_event) {
    return;
  }
  events_ = k_none_event;
  update();
}

void Channel::remove() {
  loop_->remove_channel(this);
}

void Channel::update() {
  loop_->update_channel(this);
}

std::string Channel::events_to_string() const {
  return events_to_string(fd_, events_);
}

std::string Channel::events_to_string(socket_t fd, int events) {
  std::ostringstream oss;
  oss << fd << ": ";

  bool first = true;
  const auto append = [&](int flag, const char* name) {
    if ((events & flag) == 0) {
      return;
    }
    if (!first) {
      oss << ' ';
    }
    first = false;
    oss << name;
  };

  // Iterate over the known flags instead of individual bits: POLLIN and
  // friends have different values on Winsock than on POSIX.
  append(POLLIN, "IN");
  append(POLLPRI, "PRI");
  append(POLLOUT, "OUT");
  append(POLLERR, "ERR");
  append(POLLHUP, "HUP");
  append(POLLNVAL, "NVAL");
  return oss.str();
}

}  // namespace cppkit::net