#include <cppkit/http/HttpClient.h>

#include <cppkit/http/HttpParser.h>
#include <cppkit/http/HttpSerializer.h>
#include <cppkit/net/SocketsOps.h>

#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

namespace cppkit::http {
namespace {

struct ParsedUrl {
  net::InetAddress address;
  std::string host_header;
  std::string target;
};

bool is_http_prefix(std::string_view url) {
  return url.size() >= 7 && iequals(url.substr(0, 7), "http://");
}

ParsedUrl parse_url(std::string_view url) {
  if (url.size() >= 8 && iequals(url.substr(0, 8), "https://")) {
    throw std::invalid_argument("HttpClient does not support https:// (TLS is disabled)");
  }
  if (!is_http_prefix(url)) {
    throw std::invalid_argument("HttpClient requires an http:// URL");
  }

  const std::string_view rest = url.substr(7);
  const std::size_t authority_end = rest.find_first_of("/?");
  const std::string_view authority =
      authority_end == std::string_view::npos ? rest : rest.substr(0, authority_end);
  if (authority.empty()) {
    throw std::invalid_argument("HttpClient URL has no host");
  }

  std::string host;
  std::string port_text = "80";
  if (authority.front() == '[') {
    const std::size_t close = authority.find(']');
    if (close == std::string_view::npos) {
      throw std::invalid_argument("HttpClient URL has an invalid IPv6 host");
    }
    host = std::string(authority.substr(1, close - 1));
    if (close + 1 < authority.size()) {
      if (authority[close + 1] != ':') {
        throw std::invalid_argument("HttpClient URL has an invalid IPv6 host");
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
    throw std::invalid_argument("HttpClient URL has no host");
  }

  std::uint16_t port = 80;
  const auto [end, error] =
      std::from_chars(port_text.data(), port_text.data() + port_text.size(), port);
  if (error != std::errc() || end != port_text.data() + port_text.size() || port == 0) {
    throw std::invalid_argument("HttpClient URL has an invalid port");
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

  ParsedUrl parsed;
  auto resolved = net::InetAddress::try_resolve(host, port);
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
                              std::string("HTTP client timeout during ") + what);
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
                              std::string("HTTP client timeout during ") + what);
    }
    const int error = net::sockets::last_error();
    if (!net::sockets::is_interrupted(error)) {
      throw std::system_error(net::sockets::make_error_code(error), what);
    }
  }
}

}  // namespace

HttpResponse HttpClient::get(std::string_view url, HttpHeaders headers) {
  return request(Method::k_get, url, {}, std::move(headers));
}

HttpResponse HttpClient::post(std::string_view url, std::string body,
                              std::string content_type, HttpHeaders headers) {
  headers.set("Content-Type", std::move(content_type));
  return request(Method::k_post, url, std::move(body), std::move(headers));
}

HttpResponse HttpClient::request(Method method, std::string_view url, std::string body,
                                 HttpHeaders headers) {
  ParsedUrl parsed = parse_url(url);

  HttpRequest request;
  request.method = method;
  request.target = std::move(parsed.target);
  request.version = Version::k_http_11;
  request.headers = std::move(headers);
  request.body = std::move(body);
  request.keep_alive = true;

  if (!request.headers.contains("Host")) {
    request.headers.set("Host", std::move(parsed.host_header));
  }
  request.headers.set("Connection", "keep-alive");

  return perform(request, parsed.address);
}

HttpClient::~HttpClient() { close_idle_connections(); }

net::socket_t HttpClient::acquire_connection(const std::string& key) {
  std::lock_guard<std::mutex> lock(pool_mutex_);
  const auto it = idle_connections_.find(key);
  if (it == idle_connections_.end() || it->second.empty()) {
    return net::k_invalid_socket;
  }
  const net::socket_t fd = it->second.back();
  it->second.pop_back();
  return fd;
}

void HttpClient::release_connection(const std::string& key, net::socket_t fd) {
  if (fd == net::k_invalid_socket) {
    return;
  }
  std::lock_guard<std::mutex> lock(pool_mutex_);
  auto& list = idle_connections_[key];
  if (list.size() >= options_.max_idle_connections_per_host) {
    net::sockets::close(fd);
    return;
  }
  list.push_back(fd);
}

void HttpClient::close_idle_connections() {
  std::lock_guard<std::mutex> lock(pool_mutex_);
  for (auto& [key, list] : idle_connections_) {
    (void)key;
    for (net::socket_t fd : list) {
      net::sockets::close(fd);
    }
  }
  idle_connections_.clear();
}

HttpResponse HttpClient::perform(const HttpRequest& request,
                                 const net::InetAddress& address) {
  net::sockets::ensure_winsock();
  const std::string key = address.to_ip_port();
  auto serialized = try_serialize(request);
  if (!serialized) {
    throw std::system_error(serialized.error().code(), serialized.error().message());
  }
  const std::string wire = std::move(*serialized);

  for (int attempt = 0; attempt < 2; ++attempt) {
    const net::socket_t pooled = acquire_connection(key);
    const bool reused = pooled != net::k_invalid_socket;
    net::socket_t fd = pooled;

    if (fd == net::k_invalid_socket) {
      fd = net::sockets::create_nonblocking(address.family());
      const auto connect_deadline =
          std::chrono::steady_clock::now() + options_.connect_timeout;
      const int rc = net::sockets::connect(fd, address);
      if (rc != 0) {
        const int error = net::sockets::last_error();
        if (!net::sockets::is_in_progress(error)) {
          net::sockets::close(fd);
          throw std::system_error(net::sockets::make_error_code(error),
                                  "HttpClient connect");
        }
        wait_fd(fd, true, connect_deadline, "connect");
        int socket_error = 0;
        socklen_t length = static_cast<socklen_t>(sizeof(socket_error));
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR,
                         reinterpret_cast<char*>(&socket_error), &length) < 0) {
          net::sockets::close(fd);
          throw std::system_error(
              net::sockets::make_error_code(net::sockets::last_error()),
              "HttpClient getsockopt");
        }
        if (socket_error != 0) {
          net::sockets::close(fd);
          throw std::system_error(net::sockets::make_error_code(socket_error),
                                  "HttpClient connect");
        }
      }
    }

    bool received_any = false;
    try {
      const auto write_deadline =
          std::chrono::steady_clock::now() + options_.read_timeout;
      std::size_t sent = 0;
      while (sent < wire.size()) {
        const net::io_size n =
            net::sockets::write(fd, wire.data() + sent, wire.size() - sent);
        if (n > 0) {
          sent += static_cast<std::size_t>(n);
          continue;
        }
        const int error = net::sockets::last_error();
        if (net::sockets::is_would_block(error) ||
            net::sockets::is_interrupted(error)) {
          wait_fd(fd, true, write_deadline, "write");
          continue;
        }
        throw std::system_error(net::sockets::make_error_code(error),
                                "HttpClient write");
      }

      HttpParser parser(HttpParser::Mode::k_response,
                        ParseLimits{options_.max_header_bytes, options_.max_body_bytes});
      parser.set_expect_no_body(request.method == Method::k_head);
      const auto read_deadline =
          std::chrono::steady_clock::now() + options_.read_timeout;
      char buffer[64 * 1024];

      while (true) {
        const net::io_size n = net::sockets::receive(fd, buffer, sizeof(buffer));
        if (n > 0) {
          received_any = true;
          const ParseState state =
              parser.feed(std::string_view(buffer, static_cast<std::size_t>(n)));
          if (state == ParseState::k_complete) {
            HttpResponse response = parser.take_response();
            if (response.keep_alive && parser.buffered_bytes() == 0) {
              release_connection(key, fd);
            } else {
              net::sockets::close(fd);
            }
            return response;
          }
          if (state == ParseState::k_error) {
            throw std::system_error(
                cppkit::make_error_code(cppkit::errc::k_protocol),
                "HTTP response parse error: " + parser.error());
          }
          continue;
        }
        if (n == 0) {
          const ParseState state = parser.finish_eof();
          if (state == ParseState::k_complete) {
            HttpResponse response = parser.take_response();
            net::sockets::close(fd);
            return response;
          }
          throw std::system_error(
              cppkit::make_error_code(cppkit::errc::k_protocol),
              "HTTP response ended unexpectedly: " + parser.error());
        }
        const int error = net::sockets::last_error();
        if (net::sockets::is_would_block(error) ||
            net::sockets::is_interrupted(error)) {
          wait_fd(fd, false, read_deadline, "read");
          continue;
        }
        throw std::system_error(net::sockets::make_error_code(error),
                                "HttpClient read");
      }
    } catch (...) {
      net::sockets::close(fd);
      // A stale pooled connection may have been closed by the peer. Retry once
      // with a fresh connection if no response bytes arrived.
      if (reused && !received_any && attempt == 0) {
        continue;
      }
      throw;
    }
  }

  throw std::system_error(cppkit::make_error_code(cppkit::errc::k_unknown),
                          "HttpClient request failed");
}

Result<HttpResponse> HttpClient::try_request(Method method, std::string_view url,
                                             std::string body, HttpHeaders headers) {
  try {
    return request(method, url, std::move(body), std::move(headers));
  } catch (const std::system_error& error) {
    return cppkit::fail(error.code(), error.what());
  } catch (const std::invalid_argument& error) {
    return cppkit::fail(cppkit::errc::k_invalid_url, error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

Result<HttpResponse> HttpClient::try_get(std::string_view url, HttpHeaders headers) {
  return try_request(Method::k_get, url, {}, std::move(headers));
}

Result<HttpResponse> HttpClient::try_post(std::string_view url, std::string body,
                                          std::string content_type,
                                          HttpHeaders headers) {
  headers.set("Content-Type", std::move(content_type));
  return try_request(Method::k_post, url, std::move(body), std::move(headers));
}

}  // namespace cppkit::http
