#pragma once

#include <cppkit/net/Platform.h>

#include <cstddef>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <afunix.h>
#else
#include <sys/un.h>
#endif

namespace cppkit::net {

// Filesystem-path Unix domain socket address.
class UnixAddress {
 public:
  UnixAddress() noexcept;

  explicit UnixAddress(std::string_view path);

  UnixAddress(const sockaddr* address, socklen_t length) noexcept;

  const sockaddr* get_sock_addr() const noexcept {
    return reinterpret_cast<const sockaddr*>(&address_);
  }
  socklen_t length() const noexcept { return length_; }
  const std::string& path() const noexcept { return path_; }
  bool empty() const noexcept { return path_.empty(); }

  bool operator==(const UnixAddress& rhs) const noexcept { return path_ == rhs.path_; }
  bool operator!=(const UnixAddress& rhs) const noexcept { return !(*this == rhs); }

 private:
  sockaddr_un address_{};
  socklen_t length_ = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path));
  std::string path_;
};

}  // namespace cppkit::net
