#include <cppkit/net/TimerId.h>

#include <cppkit/net/EventLoop.h>

namespace cppkit::net {

void TimerId::cancel() const {
  if (loop_ != nullptr) {
    loop_->cancel_timer(*this);
  }
}

}  // namespace cppkit::net