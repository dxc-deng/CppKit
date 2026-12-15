#include <cppkit/http/WebSocketServer.h>

#include <cppkit/http/HttpParser.h>
#include <cppkit/http/HttpSerializer.h>
#include <cppkit/http/WebSocket.h>
#include <cppkit/log/Logger.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/TcpConnection.h>

#include <algorithm>
#include <any>
#include <memory>
#include <stdexcept>
#include <utility>

namespace cppkit::http {
namespace {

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

std::uint16_t close_code(std::string_view payload) {
  if (payload.size() < 2) {
    return 1005;
  }
  return static_cast<std::uint16_t>(
      (static_cast<std::uint8_t>(payload[0]) << 8) |
      static_cast<std::uint8_t>(payload[1]));
}

std::string close_reason(std::string_view payload) {
  return payload.size() <= 2 ? std::string() : std::string(payload.substr(2));
}

std::vector<std::string> split_tokens(std::string_view value) {
  std::vector<std::string> tokens;
  std::size_t begin = 0;
  while (begin <= value.size()) {
    const std::size_t comma = value.find(',', begin);
    const std::size_t end = comma == std::string_view::npos ? value.size() : comma;
    const std::string token = trim(value.substr(begin, end - begin));
    if (!token.empty()) {
      tokens.push_back(token);
    }
    if (comma == std::string_view::npos) {
      break;
    }
    begin = comma + 1;
  }
  return tokens;
}

net::TcpServer::Options make_tcp_options(const WebSocketServer::Options& options) {
  net::TcpServer::Options tcp;
  tcp.thread_num = options.thread_num;
  tcp.connection_filter_factory = options.connection_filter_factory;
  return tcp;
}

}  // namespace

struct WebSocketServer::ConnectionState {
  explicit ConnectionState(const WebSocketServer::Options& options)
      : http_parser(HttpParser::Mode::k_request,
                    ParseLimits{options.max_header_bytes, options.max_message_bytes}),
        frame_parser(true, WebSocketFrameLimits{options.max_message_bytes}) {}

  HttpParser http_parser;
  WebSocketFrameParser frame_parser;
  WebSocketConnection::Ptr ws;
  bool upgraded = false;
};

WebSocketConnection::WebSocketConnection(net::TcpConnectionPtr connection,
                                         HttpRequest request, std::string protocol)
    : tcp_(std::move(connection)),
      request_(std::move(request)),
      protocol_(std::move(protocol)) {}

void WebSocketConnection::send_text(std::string_view text) {
  if (open_.load(std::memory_order_acquire)) {
    send_frame(WebSocketOpcode::k_text, text);
  }
}

void WebSocketConnection::send_binary(std::string_view data) {
  if (open_.load(std::memory_order_acquire)) {
    send_frame(WebSocketOpcode::k_binary, data);
  }
}

void WebSocketConnection::ping(std::string_view payload) {
  if (open_.load(std::memory_order_acquire)) {
    send_frame(WebSocketOpcode::k_ping, payload);
  }
}

void WebSocketConnection::pong(std::string_view payload) {
  if (open_.load(std::memory_order_acquire)) {
    send_frame(WebSocketOpcode::k_pong, payload);
  }
}

void WebSocketConnection::close(std::uint16_t code, std::string_view reason) {
  if (!open_.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  std::string payload;
  payload.push_back(static_cast<char>((code >> 8) & 0xFF));
  payload.push_back(static_cast<char>(code & 0xFF));
  payload.append(reason.data(), reason.size());
  send_frame(WebSocketOpcode::k_close, payload);
  if (tcp_) {
    tcp_->shutdown();
    tcp_.reset();
  }
}

void WebSocketConnection::close_from_peer(std::uint16_t code, std::string_view reason) {
  if (!open_.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  std::string payload;
  payload.push_back(static_cast<char>((code >> 8) & 0xFF));
  payload.push_back(static_cast<char>(code & 0xFF));
  payload.append(reason.data(), reason.size());
  send_frame(WebSocketOpcode::k_close, payload);
  if (tcp_) {
    tcp_->shutdown();
    tcp_.reset();
  }
}

void WebSocketConnection::send_frame(WebSocketOpcode opcode, std::string_view payload) {
  if (tcp_) {
    tcp_->send(websocket_encode_frame(opcode, payload, true, false));
  }
}

WebSocketServer::WebSocketServer(net::EventLoop* loop,
                                 const net::InetAddress& listen_address,
                                 std::string name)
    : WebSocketServer(loop, listen_address, std::move(name), Options{}) {}

WebSocketServer::WebSocketServer(net::EventLoop* loop,
                                 const net::InetAddress& listen_address, std::string name,
                                 Options options)
    : server_(loop, listen_address, std::move(name), make_tcp_options(options)),
      options_(std::move(options)) {
  server_.set_connection_callback(
      [this](const net::TcpConnectionPtr& connection) { on_connection(connection); });
  server_.set_message_callback([this](const net::TcpConnectionPtr& connection,
                                      net::Buffer* buffer, net::ReceiveTime receive_time) {
    on_message(connection, buffer, receive_time);
  });
}

WebSocketServer::~WebSocketServer() {
  // Stop while all members are still alive: TcpServer teardown invokes the
  // per-connection callbacks, which access connections_ and the handlers.
  try {
    server_.stop();
  } catch (...) {
  }
  server_.set_connection_callback({});
  server_.set_message_callback({});
}

Status WebSocketServer::start() { return server_.start(); }

void WebSocketServer::stop() { server_.stop(); }

std::vector<WebSocketConnection::Ptr> WebSocketServer::connections() const {
  std::lock_guard<std::mutex> lock(connections_mutex_);
  std::vector<WebSocketConnection::Ptr> result;
  result.reserve(connections_.size());
  for (const auto& [name, connection] : connections_) {
    (void)name;
    result.push_back(connection);
  }
  return result;
}

void WebSocketServer::on_connection(const net::TcpConnectionPtr& connection) {
  if (connection->connected()) {
    connection->set_context(std::make_shared<ConnectionState>(options_));
    return;
  }

  auto* holder = std::any_cast<std::shared_ptr<ConnectionState>>(
      connection->mutable_context());
  if (holder != nullptr && *holder != nullptr) {
    auto& state = **holder;
    if (state.ws) {
      const bool was_open = state.ws->open();
      state.ws->open_.store(false, std::memory_order_release);
      if (was_open && close_handler_) {
        try {
          close_handler_(state.ws, 1006, "connection closed");
        } catch (...) {
          report_error(from_exception(std::current_exception()));
        }
      }
      state.ws->tcp_.reset();
      remove_connection(connection->name());
    }
  }
}

void WebSocketServer::on_message(const net::TcpConnectionPtr& connection,
                                 net::Buffer* buffer, net::ReceiveTime) {
  if (buffer == nullptr || buffer->readable_bytes() == 0) {
    return;
  }

  auto* holder = std::any_cast<std::shared_ptr<ConnectionState>>(
      connection->mutable_context());
  if (holder == nullptr || *holder == nullptr) {
    connection->force_close();
    return;
  }
  auto& state = **holder;

  if (!state.upgraded) {
    const ParseState result = state.http_parser.feed(buffer->view());
    buffer->retrieve_all();
    if (result == ParseState::k_error) {
      const ParseError* error = state.http_parser.parse_error();
      send_handshake_error(connection, error != nullptr ? error->http_status : 400,
                           error != nullptr ? error->detail
                                            : std::string("malformed handshake"));
      return;
    }
    if (result == ParseState::k_need_more) {
      return;
    }

    const HttpRequest request = state.http_parser.take_request();
    const std::string leftover = state.http_parser.take_buffered_data();

    if (request.method != Method::k_get) {
      send_handshake_error(connection, 405, "WebSocket handshake requires GET");
      return;
    }
    if (request.version != Version::k_http_11) {
      send_handshake_error(connection, 400, "WebSocket handshake requires HTTP/1.1");
      return;
    }
    if (!options_.path.empty() && request.path() != options_.path) {
      send_handshake_error(connection, 404, "WebSocket endpoint not found");
      return;
    }
    if (!header_has_token(request.headers, "Upgrade", "websocket") ||
        !header_has_token(request.headers, "Connection", "Upgrade")) {
      send_handshake_error(connection, 400, "missing WebSocket upgrade headers");
      return;
    }
    if (request.headers.get("Sec-WebSocket-Version") != "13") {
      send_handshake_error(connection, 426, "unsupported WebSocket version");
      return;
    }
    const std::string key = request.headers.get("Sec-WebSocket-Key");
    if (key.empty()) {
      send_handshake_error(connection, 400, "missing Sec-WebSocket-Key");
      return;
    }

    std::string selected_protocol;
    const std::string offered_protocols =
        request.headers.get("Sec-WebSocket-Protocol");
    if (!offered_protocols.empty() && !options_.subprotocols.empty()) {
      const std::vector<std::string> offered = split_tokens(offered_protocols);
      for (const auto& supported : options_.subprotocols) {
        if (std::find(offered.begin(), offered.end(), supported) != offered.end()) {
          selected_protocol = supported;
          break;
        }
      }
    }

    HttpResponse response;
    response.version = Version::k_http_11;
    response.status = 101;
    response.headers.set("Upgrade", "websocket");
    response.headers.set("Connection", "Upgrade");
    response.headers.set("Sec-WebSocket-Accept", websocket_accept_key(key));
    if (!selected_protocol.empty()) {
      response.headers.set("Sec-WebSocket-Protocol", selected_protocol);
    }
    auto wire = serialize(response);
    if (!wire) {
      report_error(wire.error());
      connection->force_close();
      return;
    }
    connection->send(*wire);

    state.ws = WebSocketConnection::Ptr(
        new WebSocketConnection(connection, request, std::move(selected_protocol)));
    state.upgraded = true;

    {
      std::lock_guard<std::mutex> lock(connections_mutex_);
      connections_[connection->name()] = state.ws;
    }

    if (open_handler_) {
      try {
        open_handler_(state.ws);
      } catch (...) {
        report_error(from_exception(std::current_exception()));
        state.ws->close(1011, "handler error");
        return;
      }
    }
    if (!leftover.empty()) {
      process_frames(*holder, leftover);
    }
    return;
  }

  const std::string data(buffer->peek(), buffer->readable_bytes());
  buffer->retrieve_all();
  process_frames(*holder, data);
}

void WebSocketServer::process_frames(const std::shared_ptr<ConnectionState>& state,
                                     std::string_view data) {
  if (!state->ws) {
    return;
  }

  if (state->frame_parser.feed(data) == WebSocketFrameParser::Result::k_error) {
    const std::string name = state->ws->tcp_connection()->name();
    state->ws->close(1002, "WebSocket protocol error");
    remove_connection(name);
    return;
  }

  while (state->frame_parser.has_message()) {
    WebSocketMessage message = state->frame_parser.take_message();
    if (message_handler_) {
      try {
        message_handler_(state->ws, message);
      } catch (...) {
        report_error(from_exception(std::current_exception()));
        state->ws->close(1011, "handler error");
        return;
      }
    }
  }

  while (state->frame_parser.has_control()) {
    WebSocketControl control = state->frame_parser.take_control();
    if (control.opcode == WebSocketOpcode::k_ping) {
      state->ws->pong(control.payload);
      continue;
    }
    if (control.opcode == WebSocketOpcode::k_pong) {
      continue;
    }
    if (control.opcode == WebSocketOpcode::k_close) {
      const std::string name = state->ws->tcp_connection()->name();
      const std::uint16_t code = close_code(control.payload);
      const std::string reason = close_reason(control.payload);
      if (close_handler_) {
        try {
          close_handler_(state->ws, code, reason);
        } catch (...) {
          report_error(from_exception(std::current_exception()));
        }
      }
      state->ws->close_from_peer(code == 1005 ? 1000 : code, reason);
      remove_connection(name);
      return;
    }
  }
}

void WebSocketServer::send_handshake_error(const net::TcpConnectionPtr& connection,
                                           int status, std::string_view message) {
  HttpResponse response;
  response.version = Version::k_http_11;
  response.status = status;
  response.keep_alive = false;
  response.headers.set("Connection", "close");
  response.headers.set("Content-Type", "text/plain");
  if (status == 426) {
    response.headers.set("Sec-WebSocket-Version", "13");
  }
  response.body = std::string(message) + "\n";
  auto wire = serialize(response);
  if (!wire) {
    report_error(wire.error());
    connection->force_close();
    return;
  }
  connection->send(*wire);
  connection->shutdown();
}

void WebSocketServer::remove_connection(const std::string& name) {
  std::lock_guard<std::mutex> lock(connections_mutex_);
  connections_.erase(name);
}

void WebSocketServer::report_error(Error error) noexcept {
  if (error_handler_) {
    try {
      error_handler_(error);
    } catch (...) {
    }
    return;
  }
  try {
    ::cppkit::log::error("WebSocketServer: {}", error.message());
  } catch (...) {
  }
}

}  // namespace cppkit::http
