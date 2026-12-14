#include <cppkit/http/WebSocketClient.h>

#include <cppkit/http/HttpParser.h>
#include <cppkit/http/HttpSerializer.h>
#include <cppkit/http/WebSocket.h>
#include <cppkit/net/InetAddress.h>
#include <cppkit/net/SocketsOps.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <stdexcept>
#include <string>
#include <system_error>

namespace cppkit::http {
namespace {

struct WsUrl {
  net::InetAddress address;
  std::string host_header;
  std::string target;
};

bool is_ws_prefix(std::string_view url) {
  return url.size() >= 5 && iequals(url.substr(0, 5), "ws://");
}

WsUrl parse_ws_url(std::string_view url) {
  if (url.size() >= 6 && iequals(url.substr(0, 6), "wss://")) {
    throw std::invalid_argument("WebSocketClient does not support wss:// (TLS is disabled)");
  }
  if (!is_ws_prefix(url)) {
    throw std::invalid_argument("WebSocketClient requires a ws:// URL");
  }

  const std::string_view rest = url.substr(5);
  const std::size_t authority_end = rest.find_first_of("/?");
  const std::string_view authority =
      authority_end == std::string_view::npos ? rest : rest.substr(0, authority_end);
  if (authority.empty()) {
    throw std::invalid_argument("WebSocketClient URL has no host");
  }

  std::string host;
  std::string port_text = "80";
  if (authority.front() == '[') {
    const std::size_t close = authority.find(']');
    if (close == std::string_view::npos) {
      throw std::invalid_argument("WebSocketClient URL has an invalid IPv6 host");
    }
    host = std::string(authority.substr(1, close - 1));
    if (close + 1 < authority.size()) {
      if (authority[close + 1] != ':') {
        throw std::invalid_argument("WebSocketClient URL has an invalid IPv6 host");
      }
      port_text = std::string(authority.substr(close + 2));
    }
  } else {
    const std::size_t colon = authority.rfind(':');
    if (colon == std::string_view::npos) {
      host = std::string(authority);
    } else {
      host = std::string(authority.substr(0, colon));
      port_text = std::string(authority.substr(colon + 1));
    }
  }
  if (host.empty()) {
    throw std::invalid_argument("WebSocketClient URL has no host");
  }

  std::uint16_t port = 80;
  const auto [end, error] =
      std::from_chars(port_text.data(), port_text.data() + port_text.size(), port);
  if (error != std::errc() || end != port_text.data() + port_text.size() || port == 0) {
    throw std::invalid_argument("WebSocketClient URL has an invalid port");
  }

  std::string target;
  if (authority_end == std::string_view::npos) {
    target = "/";
  } else if (rest[authority_end] == '?') {
    target = "/";
    target.append(rest.substr(authority_end));
  } else {
    target = std::string(rest.substr(authority_end));
  }

  WsUrl parsed;
  auto resolved = net::InetAddress::resolve(host, port);
  if (!resolved) {
    throw std::system_error(resolved.error().code(), resolved.error().message());
  }
  parsed.address = std::move(*resolved);
  parsed.host_header = host.find(':') != std::string::npos ? "[" + host + "]" : host;
  if (port != 80) {
    parsed.host_header += ":" + std::to_string(port);
  }
  parsed.target = std::move(target);
  return parsed;
}

void wait_fd(net::socket_t fd, bool for_write, std::chrono::steady_clock::time_point deadline,
             const char* what) {
  while (true) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
      throw std::system_error(cppkit::make_error_code(cppkit::errc::k_timeout),
                              std::string("WebSocket client timeout during ") + what);
    }
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    timeval timeout{static_cast<long>(remaining / 1000),
                    static_cast<long>((remaining % 1000) * 1000)};

    fd_set readfds;
    fd_set writefds;
    FD_ZERO(&readfds);
    FD_ZERO(&writefds);
    if (for_write) {
      FD_SET(fd, &writefds);
    } else {
      FD_SET(fd, &readfds);
    }

#ifdef _WIN32
    const int max_fd_plus_one = 0;
#else
    const int max_fd_plus_one = static_cast<int>(fd) + 1;
#endif
    const int ready = ::select(max_fd_plus_one, for_write ? nullptr : &readfds,
                               for_write ? &writefds : nullptr, nullptr, &timeout);
    if (ready > 0) {
      return;
    }
    if (ready == 0) {
      throw std::system_error(cppkit::make_error_code(cppkit::errc::k_timeout),
                              std::string("WebSocket client timeout during ") + what);
    }
    const int error = net::sockets::last_error();
    if (!net::sockets::is_interrupted(error)) {
      throw std::system_error(net::sockets::make_error_code(error), what);
    }
  }
}

void send_all(net::socket_t fd, std::string_view data,
              std::chrono::steady_clock::time_point deadline) {
  std::size_t sent = 0;
  while (sent < data.size()) {
    const net::io_size n = net::sockets::write(fd, data.data() + sent, data.size() - sent);
    if (n > 0) {
      sent += static_cast<std::size_t>(n);
      continue;
    }
    const int error = net::sockets::last_error();
    if (net::sockets::is_would_block(error) || net::sockets::is_interrupted(error)) {
      wait_fd(fd, true, deadline, "write");
      continue;
    }
    throw std::system_error(net::sockets::make_error_code(error), "WebSocket write");
  }
}

bool header_has_token(const HttpHeaders& headers, std::string_view name,
                      std::string_view token) {
  const std::string value = headers.get(name);
  std::size_t begin = 0;
  while (begin <= value.size()) {
    const std::size_t comma = value.find(',', begin);
    const std::size_t end = comma == std::string::npos ? value.size() : comma;
    if (iequals(trim(std::string_view(value).substr(begin, end - begin)), token)) {
      return true;
    }
    if (comma == std::string::npos) {
      break;
    }
    begin = comma + 1;
  }
  return false;
}

}  // namespace

WebSocketClient::WebSocketClient(WebSocketClientOptions options)
    : options_(options),
      parser_(false, WebSocketFrameLimits{options.max_message_bytes}) {}

WebSocketClient::~WebSocketClient() { close_socket(); }

void WebSocketClient::connect_impl(std::string_view url) {
  close_socket();
  connected_ = false;

  const WsUrl parsed = parse_ws_url(url);
  net::sockets::ensure_winsock();
  parser_.reset();
  fd_ = net::sockets::create_nonblocking(parsed.address.family());

  const auto connect_deadline = std::chrono::steady_clock::now() + options_.connect_timeout;
  const int rc = net::sockets::connect(fd_, parsed.address);
  if (rc != 0) {
    const int error = net::sockets::last_error();
    if (!net::sockets::is_in_progress(error)) {
      close_socket();
      throw std::system_error(net::sockets::make_error_code(error),
                              "WebSocket connect");
    }
    wait_fd(fd_, true, connect_deadline, "connect");
    int socket_error = 0;
    socklen_t length = static_cast<socklen_t>(sizeof(socket_error));
    if (::getsockopt(fd_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socket_error),
                     &length) < 0) {
      close_socket();
      throw std::system_error(net::sockets::make_error_code(net::sockets::last_error()),
                              "WebSocket getsockopt");
    }
    if (socket_error != 0) {
      close_socket();
      throw std::system_error(net::sockets::make_error_code(socket_error),
                              "WebSocket connect");
    }
  }

  const std::string key = websocket_generate_key();
  HttpRequest request;
  request.method = Method::k_get;
  request.target = parsed.target;
  request.version = Version::k_http_11;
  request.headers.set("Host", parsed.host_header);
  request.headers.set("Upgrade", "websocket");
  request.headers.set("Connection", "Upgrade");
  request.headers.set("Sec-WebSocket-Key", key);
  request.headers.set("Sec-WebSocket-Version", "13");
  if (!options_.subprotocols.empty()) {
    std::string protocols;
    for (const auto& protocol : options_.subprotocols) {
      if (!protocols.empty()) {
        protocols += ", ";
      }
      protocols += protocol;
    }
    request.headers.set("Sec-WebSocket-Protocol", std::move(protocols));
  }
  request.keep_alive = true;

  const auto write_deadline = std::chrono::steady_clock::now() + options_.read_timeout;
  auto handshake = serialize(request);
  if (!handshake) {
    close_socket();
    throw std::system_error(handshake.error().code(), handshake.error().message());
  }
  send_all(fd_, *handshake, write_deadline);

  HttpParser response_parser(
      HttpParser::Mode::k_response,
      ParseLimits{options_.max_header_bytes, options_.max_message_bytes});
  const auto read_deadline = std::chrono::steady_clock::now() + options_.read_timeout;
  char buffer[64 * 1024];

  while (true) {
    const net::io_size n = net::sockets::receive(fd_, buffer, sizeof(buffer));
    if (n > 0) {
      const ParseState state =
          response_parser.feed(std::string_view(buffer, static_cast<std::size_t>(n)));
      if (state == ParseState::k_complete) {
        break;
      }
      if (state == ParseState::k_error) {
        close_socket();
        const ParseError* parse_error = response_parser.parse_error();
        throw std::system_error(
            cppkit::make_error_code(cppkit::errc::k_protocol),
            "WebSocket handshake parse error: " +
                (parse_error != nullptr ? parse_error->detail : std::string()));
      }
      continue;
    }
    if (n == 0) {
      close_socket();
      throw std::system_error(cppkit::make_error_code(cppkit::errc::k_closed),
                              "WebSocket handshake connection closed");
    }
    const int error = net::sockets::last_error();
    if (net::sockets::is_would_block(error) || net::sockets::is_interrupted(error)) {
      wait_fd(fd_, false, read_deadline, "handshake");
      continue;
    }
    close_socket();
    throw std::system_error(net::sockets::make_error_code(error),
                            "WebSocket handshake read");
  }

  const HttpResponse response = response_parser.take_response();
  if (response.status != 101 ||
      !header_has_token(response.headers, "Upgrade", "websocket") ||
      !header_has_token(response.headers, "Connection", "Upgrade")) {
    close_socket();
    throw std::system_error(cppkit::make_error_code(cppkit::errc::k_handshake_failed),
                              "WebSocket handshake was rejected");
  }
  if (response.headers.get("Sec-WebSocket-Accept") != websocket_accept_key(key)) {
    close_socket();
    throw std::system_error(cppkit::make_error_code(cppkit::errc::k_handshake_failed),
                              "WebSocket handshake accept key mismatch");
  }

  const std::string selected_protocol = response.headers.get("Sec-WebSocket-Protocol");
  if (!selected_protocol.empty()) {
    if (std::find(options_.subprotocols.begin(), options_.subprotocols.end(),
                  selected_protocol) == options_.subprotocols.end()) {
      close_socket();
      throw std::system_error(
          cppkit::make_error_code(cppkit::errc::k_handshake_failed),
          "WebSocket server selected an unrequested subprotocol");
    }
    protocol_ = selected_protocol;
  } else {
    protocol_.clear();
  }

  const std::string leftover = response_parser.take_buffered_data();
  if (!leftover.empty() &&
      parser_.feed(leftover) == WebSocketFrameParser::Result::k_error) {
    close_socket();
    {
        const WebSocketParseError* parse_error = parser_.parse_error();
        throw std::system_error(
            cppkit::make_error_code(cppkit::errc::k_protocol),
            "WebSocket frame parse error: " +
                (parse_error != nullptr ? parse_error->detail : std::string()));
      }
  }

  connected_ = true;
}

void WebSocketClient::send_frame(WebSocketOpcode opcode, std::string_view payload) {
  if (!connected_ || fd_ == net::k_invalid_socket) {
    return;
  }
  const auto deadline = std::chrono::steady_clock::now() + options_.read_timeout;
  send_all(fd_, websocket_encode_frame(opcode, payload, true, true), deadline);
}

void WebSocketClient::send_text_impl(std::string_view text) {
  send_frame(WebSocketOpcode::k_text, text);
}

void WebSocketClient::send_binary_impl(std::string_view data) {
  send_frame(WebSocketOpcode::k_binary, data);
}

void WebSocketClient::ping_impl(std::string_view payload) {
  send_frame(WebSocketOpcode::k_ping, payload);
}

std::optional<WebSocketMessage> WebSocketClient::receive_impl() {
  const auto deadline = std::chrono::steady_clock::now() + options_.read_timeout;
  char buffer[64 * 1024];

  while (true) {
    if (parser_.has_message()) {
      return parser_.take_message();
    }

    while (parser_.has_control()) {
      WebSocketControl control = parser_.take_control();
      if (control.opcode == WebSocketOpcode::k_ping) {
        send_frame(WebSocketOpcode::k_pong, control.payload);
        continue;
      }
      if (control.opcode == WebSocketOpcode::k_pong) {
        continue;
      }
      if (control.opcode == WebSocketOpcode::k_close) {
        if (connected_) {
          send_frame(WebSocketOpcode::k_close, control.payload);
        }
        close_socket();
        return std::nullopt;
      }
    }

    if (!connected_ || fd_ == net::k_invalid_socket) {
      return std::nullopt;
    }

    const net::io_size n = net::sockets::receive(fd_, buffer, sizeof(buffer));
    if (n > 0) {
      if (parser_.feed(std::string_view(buffer, static_cast<std::size_t>(n))) ==
          WebSocketFrameParser::Result::k_error) {
        close_socket();
        {
        const WebSocketParseError* parse_error = parser_.parse_error();
        throw std::system_error(
            cppkit::make_error_code(cppkit::errc::k_protocol),
            "WebSocket frame parse error: " +
                (parse_error != nullptr ? parse_error->detail : std::string()));
      }
      }
      continue;
    }
    if (n == 0) {
      close_socket();
      return std::nullopt;
    }

    const int error = net::sockets::last_error();
    if (net::sockets::is_would_block(error) || net::sockets::is_interrupted(error)) {
      wait_fd(fd_, false, deadline, "read");
      continue;
    }
    close_socket();
    throw std::system_error(net::sockets::make_error_code(error), "WebSocket read");
  }
}

Status WebSocketClient::connect(std::string_view url) {
  try {
    connect_impl(url);
    return cppkit::ok();
  } catch (const std::system_error& error) {
    return cppkit::fail(error.code(), error.what());
  } catch (const std::invalid_argument& error) {
    return cppkit::fail(cppkit::errc::k_invalid_url, error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

Status WebSocketClient::send_text(std::string_view text) {
  if (!connected_) {
    return cppkit::fail(cppkit::errc::k_not_connected,
                        "WebSocket client is not connected");
  }
  try {
    send_text_impl(text);
    return cppkit::ok();
  } catch (const std::system_error& error) {
    return cppkit::fail(error.code(), error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

Status WebSocketClient::send_binary(std::string_view data) {
  if (!connected_) {
    return cppkit::fail(cppkit::errc::k_not_connected,
                        "WebSocket client is not connected");
  }
  try {
    send_binary_impl(data);
    return cppkit::ok();
  } catch (const std::system_error& error) {
    return cppkit::fail(error.code(), error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

Status WebSocketClient::ping(std::string_view payload) {
  if (!connected_) {
    return cppkit::fail(cppkit::errc::k_not_connected,
                        "WebSocket client is not connected");
  }
  try {
    ping_impl(payload);
    return cppkit::ok();
  } catch (const std::system_error& error) {
    return cppkit::fail(error.code(), error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

Result<std::optional<WebSocketMessage>> WebSocketClient::receive() {
  if (!connected_) {
    return cppkit::fail(cppkit::errc::k_not_connected,
                        "WebSocket client is not connected");
  }
  try {
    return receive_impl();
  } catch (const std::system_error& error) {
    return cppkit::fail(error.code(), error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

void WebSocketClient::close(std::uint16_t code, std::string_view reason) {
  if (!connected_) {
    close_socket();
    return;
  }
  std::string payload;
  payload.push_back(static_cast<char>((code >> 8) & 0xFF));
  payload.push_back(static_cast<char>(code & 0xFF));
  payload.append(reason.data(), reason.size());
  send_frame(WebSocketOpcode::k_close, payload);
  connected_ = false;
  close_socket();
}

void WebSocketClient::close_socket() noexcept {
  if (fd_ != net::k_invalid_socket) {
    net::sockets::close(fd_);
    fd_ = net::k_invalid_socket;
  }
  connected_ = false;
}

}  // namespace cppkit::http
