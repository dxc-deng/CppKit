#include <cppkit/coro/Task.h>

#include <cppkit/log/Logger.h>

#include <exception>

namespace cppkit::coro::detail {

void log_unhandled_exception(std::exception_ptr exception) noexcept {
  try {
    std::rethrow_exception(exception);
  } catch (const std::exception& ex) {
    ::cppkit::log::error("Unhandled exception in detached coroutine: {}", ex.what());
  } catch (...) {
    ::cppkit::log::error("Unknown exception in detached coroutine");
  }
}

}  // namespace cppkit::coro::detail