#include <cppkit/Error.h>

#include <string>

namespace cppkit {
namespace {

class CppKitCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "cppkit"; }

  std::string message(int value) const override {
    switch (static_cast<errc>(value)) {
      case errc::k_cancelled:
        return "operation cancelled";
      case errc::k_timeout:
        return "operation timed out";
      case errc::k_closed:
        return "operation on a closed object";
      case errc::k_not_connected:
        return "not connected";
      case errc::k_already_connected:
        return "already connected";
      case errc::k_protocol:
        return "protocol error";
      case errc::k_invalid_url:
        return "invalid URL";
      case errc::k_not_found:
        return "not found";
      case errc::k_invalid_value:
        return "invalid value";
      case errc::k_resolution_failed:
        return "name resolution failed";
      case errc::k_handshake_failed:
        return "handshake failed";
      case errc::k_unsupported:
        return "operation not supported";
      case errc::k_rejected:
        return "operation rejected";
      case errc::k_overflow:
        return "capacity exceeded";
      case errc::k_shutdown:
        return "component is shutting down";
      case errc::k_invalid_state:
        return "invalid state";
      case errc::k_io:
        return "I/O error";
      case errc::k_unknown:
      default:
        return "unknown error";
    }
  }
};

}  // namespace

const std::error_category& cppkit_category() noexcept {
  static const CppKitCategory category;
  return category;
}

std::error_code make_error_code(errc value) noexcept {
  return {static_cast<int>(value), cppkit_category()};
}

std::string Error::message() const {
  if (!code_) {
    return {};
  }

  std::string result = code_.message();
  if (!context_.empty()) {
    result += ": ";
    result += context_;
  }
  return result;
}

Error from_exception(std::exception_ptr exception) noexcept {
  if (!exception) {
    return Error(make_error_code(errc::k_unknown));
  }

  try {
    std::rethrow_exception(exception);
  } catch (const std::system_error& error) {
    return Error(error.code(), error.what());
  } catch (const std::exception& error) {
    return Error(make_error_code(errc::k_unknown), error.what());
  } catch (...) {
    return Error(make_error_code(errc::k_unknown), "unknown exception");
  }
}

}  // namespace cppkit
