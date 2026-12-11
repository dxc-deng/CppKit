#include <cppkit/net/UnixAddress.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace cppkit::net {

UnixAddress::UnixAddress() noexcept {
  address_.sun_family = AF_UNIX;
  length_ = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path));
}

UnixAddress::UnixAddress(std::string_view path) {
  if (path.empty()) {
    throw std::invalid_argument("UnixAddress path must not be empty");
  }
  if (path.size() + 1 > sizeof(address_.sun_path)) {
    throw std::invalid_argument("UnixAddress path is too long");
  }

  address_.sun_family = AF_UNIX;
  std::memcpy(address_.sun_path, path.data(), path.size());
  address_.sun_path[path.size()] = '\0';
  length_ = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + path.size() + 1);
  path_ = std::string(path);
}

UnixAddress::UnixAddress(const sockaddr* address, socklen_t length) noexcept {
  length_ = length;
  if (address != nullptr) {
    std::memcpy(&address_, address, static_cast<std::size_t>(length_));
  }
  if (length_ > static_cast<socklen_t>(offsetof(sockaddr_un, sun_path))) {
    const std::size_t available =
        std::min<std::size_t>(static_cast<std::size_t>(length_) -
                                  offsetof(sockaddr_un, sun_path),
                              sizeof(address_.sun_path));
    std::size_t path_length = 0;
    while (path_length < available && address_.sun_path[path_length] != '\0') {
      ++path_length;
    }
    path_.assign(address_.sun_path, path_length);
  }
}

}  // namespace cppkit::net
