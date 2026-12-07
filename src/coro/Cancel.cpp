#include <cppkit/coro/Cancel.h>

namespace cppkit::coro {
namespace {

thread_local std::stop_token t_current_token;

}  // namespace

std::stop_token current_cancellation_token() noexcept { return t_current_token; }

void set_current_cancellation_token(std::stop_token token) noexcept {
  t_current_token = std::move(token);
}

}  // namespace cppkit::coro
