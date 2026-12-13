#pragma once

#include <string>
#include <string_view>

namespace cppkit::http {

// RFC 6455 handshake helpers.
std::string websocket_accept_key(std::string_view client_key);
std::string websocket_generate_key();

}  // namespace cppkit::http
