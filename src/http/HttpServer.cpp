#include <cppkit/http/HttpServer.h>

#include <cppkit/http/HttpParser.h>
#include <cppkit/http/HttpSerializer.h>
#include <cppkit/net/Buffer.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/TcpConnection.h>

#include <any>
#include <cstdio>
#include <ctime>
#include <memory>
#include <stdexcept>
#include <utility>

namespace cppkit::http {
namespace {

net::TcpServer::Options make_tcp_options(const HttpServer::Options& options) {
  net::TcpServer::Options tcp;
  tcp.thread_num = options.thread_num;
  tcp.idle_timeout = options.idle_timeout;
  tcp.max_connections = options.max_connections;
  tcp.connection_filter_factory = options.connection_filter_factory;
  return tcp;
}

std::string http_date() {
  static constexpr const char* k_days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static constexpr const char* k_months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

  const std::time_t now = std::time(nullptr);
  std::tm parts{};
#ifdef _WIN32
  if (gmtime_s(&parts, &now) != 0) {
    return {};
  }
#else
  if (gmtime_r(&now, &parts) == nullptr) {
    return {};
  }
#endif

  char buffer[64] = {};
  std::snprintf(buffer, sizeof(buffer), "%s, %02d %s %04d %02d:%02d:%02d GMT",
                k_days[parts.tm_wday], parts.tm_mday, k_months[parts.tm_mon],
                parts.tm_year + 1900, parts.tm_hour, parts.tm_min, parts.tm_sec);
  return buffer;
}

}  // namespace

struct HttpServer::ConnectionState {
  explicit ConnectionState(ParseLimits limits)
      : parser(HttpParser::Mode::k_request, limits) {}

  HttpParser parser;
  HttpResponseStream::Ptr stream;
};

HttpServer::HttpServer(net::EventLoop* loop, const net::InetAddress& listen_address,
                       std::string name)
    : HttpServer(loop, listen_address, std::move(name), Options{}) {}

HttpServer::HttpServer(net::EventLoop* loop, const net::InetAddress& listen_address,
                       std::string name, Options options)
    : server_(loop, listen_address, std::move(name), make_tcp_options(options)),
      options_(std::move(options)) {
  server_.set_connection_callback(
      [this](const net::TcpConnectionPtr& connection) { on_connection(connection); });
  server_.set_message_callback(
      [this](const net::TcpConnectionPtr& connection, net::Buffer* buffer,
             net::ReceiveTime receive_time) {
        on_message(connection, buffer, receive_time);
      });
}

HttpServer::~HttpServer() {
  // Stop while all members are still alive: TcpServer teardown invokes the
  // per-connection callbacks, which access options_ and the route table.
  try {
    server_.stop();
  } catch (...) {
  }
  server_.set_connection_callback({});
  server_.set_message_callback({});
}

void HttpServer::add_route(std::string path, Handler handler) {
  if (path.find('{') != std::string::npos) {
    PatternRoute route;
    route.any_method = true;
    route.segments = split_path(path);
    route.handler = std::move(handler);
    pattern_routes_.push_back(std::move(route));
    return;
  }
  any_routes_[std::move(path)] = std::move(handler);
}

void HttpServer::add_route(Method method, std::string path, Handler handler) {
  if (path.find('{') != std::string::npos) {
    PatternRoute route;
    route.method = method;
    route.segments = split_path(path);
    route.handler = std::move(handler);
    pattern_routes_.push_back(std::move(route));
    return;
  }
  method_routes_[{static_cast<int>(method), std::move(path)}] = std::move(handler);
}

void HttpServer::add_stream_route(std::string path, StreamHandler handler) {
  stream_routes_[std::move(path)] = std::move(handler);
}

Status HttpServer::start() { return server_.start(); }

void HttpServer::stop() { server_.stop(); }

void HttpServer::stop_graceful(std::chrono::milliseconds timeout) {
  server_.stop_graceful(timeout);
}

void HttpServer::on_connection(const net::TcpConnectionPtr& connection) {
  if (connection->connected()) {
    connection->set_context(std::make_shared<ConnectionState>(
        ParseLimits{options_.max_header_bytes, options_.max_body_bytes}));
    return;
  }

  auto* holder = std::any_cast<std::shared_ptr<ConnectionState>>(
      connection->mutable_context());
  if (holder != nullptr && *holder != nullptr && (*holder)->stream) {
    (*holder)->stream->detach();
    (*holder)->stream.reset();
  }
}

void HttpServer::on_message(const net::TcpConnectionPtr& connection, net::Buffer* buffer,
                            net::ReceiveTime) {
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

  if (state.stream && state.stream->active()) {
    return;
  }

  ParseState result = state.parser.feed(buffer->view());
  buffer->retrieve_all();

  while (true) {
    if (result == ParseState::k_error) {
      const ParseError* error = state.parser.parse_error();
      send_error(connection, error != nullptr ? error->http_status : 400,
                 error != nullptr ? error->detail : std::string("malformed request"));
      return;
    }

    if (result == ParseState::k_need_more) {
      return;
    }

    if (result == ParseState::k_complete) {
      HttpRequest request = state.parser.take_request();
      state.parser.reset();

      const auto stream_it = stream_routes_.find(request.path());
      if (stream_it != stream_routes_.end()) {
        auto stream = HttpResponseStream::Ptr(
            new HttpResponseStream(connection, request.version,
                                   request.method == Method::k_head));
        state.stream = stream;
        try {
          stream_it->second(request, stream);
        } catch (...) {
          if (error_handler_) {
            try {
              error_handler_(from_exception(std::current_exception()));
            } catch (...) {
            }
          }
          stream->close();
        }
        if (!stream->started()) {
          stream->close();
        }
        return;
      }

      HttpResponse response;
      response.version = request.version;
      response.keep_alive = options_.keep_alive && request.keep_alive;

      try {
        dispatch(request, response);
      } catch (...) {
        const Error error = from_exception(std::current_exception());
        if (error_handler_) {
          try {
            error_handler_(error);
          } catch (...) {
          }
        }
        response = HttpResponse{};
        response.status = 500;
        response.version = request.version;
        response.headers.set("Content-Type", "text/plain");
        response.body = "internal server error: " + error.message() + "\n";
      }

      if (response.version == Version::k_unknown) {
        response.version = request.version;
      }
      response.keep_alive = options_.keep_alive && request.keep_alive;
      if (!response.keep_alive) {
        response.headers.set("Connection", "close");
      } else if (request.version == Version::k_http_10) {
        response.headers.set("Connection", "keep-alive");
      }

      response.headers.set("Date", http_date());
      response.headers.set("Server", options_.name);

      auto wire = serialize(response, request.method != Method::k_head);
      if (!wire) {
        if (error_handler_) {
          try {
            error_handler_(wire.error());
          } catch (...) {
          }
        }
        connection->force_close();
        return;
      }
      connection->send(*wire);
      if (!response.keep_alive) {
        connection->shutdown();
        return;
      }

      result = state.parser.feed({});
      continue;
    }
  }
}

std::vector<std::string> HttpServer::split_path(std::string_view path) {
  std::vector<std::string> segments;
  std::size_t offset = 0;
  while (offset <= path.size()) {
    const std::size_t separator = path.find('/', offset);
    const std::size_t end =
        separator == std::string_view::npos ? path.size() : separator;
    segments.emplace_back(path.substr(offset, end - offset));
    if (separator == std::string_view::npos) {
      break;
    }
    offset = separator + 1;
  }
  return segments;
}

bool HttpServer::match_pattern(
    const PatternRoute& route, std::string_view path,
    std::map<std::string, std::string, std::less<>>& params) {
  const std::vector<std::string> path_segments = split_path(path);
  if (route.segments.size() != path_segments.size()) {
    return false;
  }
  params.clear();
  for (std::size_t i = 0; i < route.segments.size(); ++i) {
    const std::string& pattern = route.segments[i];
    const std::string& value = path_segments[i];
    if (pattern.size() >= 3 && pattern.front() == '{' &&
        pattern.back() == '}') {
      const std::string name = pattern.substr(1, pattern.size() - 2);
      if (name.empty() || value.empty()) {
        return false;
      }
      params[name] = value;
    } else if (pattern != value) {
      return false;
    }
  }
  return true;
}

void HttpServer::run_middleware(
    std::size_t index, const HttpRequest& request, HttpResponse& response,
    const std::function<void()>& terminal) const {
  if (index >= middlewares_.size()) {
    terminal();
    return;
  }
  const Middleware& middleware = middlewares_[index];
  const std::function<void()> next = [this, index, &request, &response, &terminal] {
    run_middleware(index + 1, request, response, terminal);
  };
  middleware(request, response, next);
}

void HttpServer::dispatch(HttpRequest& request, HttpResponse& response) const {
  const std::function<void()> terminal = [this, &request, &response] {
    dispatch_route(request, response);
  };
  if (middlewares_.empty()) {
    terminal();
    return;
  }
  run_middleware(0, request, response, terminal);
}

void HttpServer::dispatch_route(HttpRequest& request, HttpResponse& response) const {
  const std::string path = request.path();
  const auto method_it =
      method_routes_.find({static_cast<int>(request.method), path});
  if (method_it != method_routes_.end()) {
    method_it->second(request, response);
    return;
  }

  const auto any_it = any_routes_.find(path);
  if (any_it != any_routes_.end()) {
    any_it->second(request, response);
    return;
  }

  for (const PatternRoute& route : pattern_routes_) {
    if (!route.any_method && route.method != request.method) {
      continue;
    }
    std::map<std::string, std::string, std::less<>> params;
    if (match_pattern(route, path, params)) {
      request.path_params = std::move(params);
      route.handler(request, response);
      return;
    }
  }

  if (fallback_) {
    fallback_(request, response);
    return;
  }

  bool path_exists = false;
  for (const auto& [key, handler] : method_routes_) {
    (void)handler;
    if (key.second == path) {
      path_exists = true;
      break;
    }
  }
  if (!path_exists) {
    for (const PatternRoute& route : pattern_routes_) {
      std::map<std::string, std::string, std::less<>> params;
      if (match_pattern(route, path, params)) {
        path_exists = true;
        break;
      }
    }
  }
  if (path_exists) {
    response.status = 405;
    response.headers.set("Allow", "GET, HEAD, POST, PUT, DELETE, PATCH, OPTIONS");
  } else {
    response.status = 404;
  }
  response.body = std::string(status_text(response.status)) + "\n";
}

void HttpServer::send_error(const net::TcpConnectionPtr& connection, int status,
                            const std::string& message) {
  HttpResponse response;
  response.status = status;
  response.version = Version::k_http_11;
  response.keep_alive = false;
  response.headers.set("Connection", "close");
  response.headers.set("Content-Type", "text/plain");
  response.headers.set("Date", http_date());
  response.headers.set("Server", options_.name);
  response.body = message.empty() ? std::string(status_text(status)) + "\n" : message + "\n";
  auto wire = serialize(response);
  if (!wire) {
    connection->force_close();
    return;
  }
  connection->send(*wire);
  connection->shutdown();
}

}  // namespace cppkit::http
