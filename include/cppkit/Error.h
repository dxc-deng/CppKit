#pragma once

#include <exception>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

namespace cppkit {

// Library-level error codes. OS errors keep their native std::error_code
// category; these values describe transport/lifecycle semantics.
enum class errc {
  k_cancelled,
  k_timeout,
  k_closed,
  k_not_connected,
  k_already_connected,
  k_protocol,
  k_invalid_url,
  k_not_found,
  k_invalid_value,
  k_resolution_failed,
  k_handshake_failed,
  k_unsupported,
  k_rejected,
  k_overflow,
  k_shutdown,
  k_invalid_state,
  k_io,
  k_unknown,
};

const std::error_category& cppkit_category() noexcept;
std::error_code make_error_code(errc value) noexcept;

class Error {
 public:
  Error() noexcept = default;
  Error(std::error_code code) noexcept : code_(code) {}
  Error(std::error_code code, std::string context)
      : code_(code), context_(std::move(context)) {}

  bool ok() const noexcept { return !code_; }
  explicit operator bool() const noexcept { return !ok(); }

  const std::error_code& code() const noexcept { return code_; }
  std::string_view context() const noexcept { return context_; }

  // Built on demand; success paths never format or allocate.
  std::string message() const;

 private:
  std::error_code code_;
  std::string context_;
};

template <typename T>
using Result = std::expected<T, Error>;

using Status = Result<void>;

using ErrorCallback = std::function<void(const Error&)>;

template <typename T>
Result<std::decay_t<T>> ok(T&& value) {
  return std::forward<T>(value);
}

inline Status ok() noexcept { return {}; }

inline std::unexpected<Error> fail(errc code) {
  return std::unexpected(Error(make_error_code(code)));
}

inline std::unexpected<Error> fail(errc code, std::string context) {
  return std::unexpected(Error(make_error_code(code), std::move(context)));
}

inline std::unexpected<Error> fail(std::error_code code,
                                   std::string context = {}) {
  return std::unexpected(Error(code, std::move(context)));
}

// Converts an exception into an Error. Coroutine cancellation should be
// handled by the caller before calling this helper.
Error from_exception(std::exception_ptr exception) noexcept;

}  // namespace cppkit

namespace std {
template <>
struct is_error_code_enum<cppkit::errc> : true_type {};
}
