#include <cppkit/http/HttpClient.h>

#include <cppkit/http/HttpParser.h>
#include <cppkit/http/HttpSerializer.h>
#include <cppkit/net/SocketsOps.h>
#include <cppkit/net/Stream.h>

#include <charconv>
#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace cppkit::http {
namespace {

struct ParsedUrl {
  std::string scheme;
  std::string host;
  std::uint16_t port = 0;
  net::InetAddress address;
  std::string key;
  std::string host_header;
  std::string target;
};

ParsedUrl parse_url(std::string_view url) {
  std::string scheme;
  std::string_view rest;
  std::uint16_t default_port = 80;
  if (url.size() >= 7 && iequals(url.substr(0, 7), "http://")) {
    scheme = "http";
    rest = url.substr(7);
  } else if (url.size() >= 8 && iequals(url.substr(0, 8), "https://")) {
    scheme = "https";
    rest = url.substr(8);
    default_port = 443;
  } else {
    throw std::invalid_argument("HttpClient requires an http:// or https:// URL");
  }

  const std::size_t authority_end = rest.find_first_of("/?");
  const std::string_view authority =
      authority_end == std::string_view::npos ? rest : rest.substr(0, authority_end);
  if (authority.empty()) {
    throw std::invalid_argument("HttpClient URL has no host");
  }

  std::string host;
  std::string port_text = std::to_string(default_port);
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

  std::uint16_t port = 0;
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
  parsed.scheme = std::move(scheme);
  parsed.host = host;
  parsed.port = port;
  auto resolved = net::InetAddress::resolve(host, port);
  if (!resolved) {
    throw std::system_error(resolved.error().code(), resolved.error().message());
  }
  parsed.address = std::move(*resolved);
  parsed.host_header = host.find(':') != std::string::npos ? "[" + host + "]" : host;
  if (port != default_port) {
    parsed.host_header += ":" + std::to_string(port);
  }
  parsed.key = parsed.scheme + "://" + parsed.host_header;
  parsed.target = std::move(target);
  return parsed;
}

}  // namespace

Result<HttpResponse> HttpClient::get(std::string_view url, HttpHeaders headers) {
  return request(Method::k_get, url, {}, std::move(headers));
}

Result<HttpResponse> HttpClient::post(std::string_view url, std::string body,
                                      std::string content_type, HttpHeaders headers) {
  headers.set("Content-Type", std::move(content_type));
  return request(Method::k_post, url, std::move(body), std::move(headers));
}

Result<HttpResponse> HttpClient::request(Method method, std::string_view url,
                                         std::string body, HttpHeaders headers) {
  try {
    return perform_request(method, url, std::move(body), std::move(headers));
  } catch (const std::system_error& error) {
    return cppkit::fail(error.code(), error.what());
  } catch (const std::invalid_argument& error) {
    return cppkit::fail(cppkit::errc::k_invalid_url, error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

HttpResponse HttpClient::perform_request(Method method, std::string_view url, std::string body,
                                         HttpHeaders headers) {
  ParsedUrl parsed = parse_url(url);
  if (parsed.scheme == "https" && !options_.transport_factory) {
    throw std::system_error(
        cppkit::make_error_code(cppkit::errc::k_unsupported),
        "HTTPS requires a TLS transport factory");
  }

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

  return perform(request, parsed.scheme, parsed.host, parsed.key, parsed.address);
}

HttpClient::~HttpClient() { close_idle_connections(); }

std::unique_ptr<net::ByteStream> HttpClient::acquire_connection(const std::string& key) {
  std::lock_guard<std::mutex> lock(pool_mutex_);
  const auto it = idle_connections_.find(key);
  if (it == idle_connections_.end() || it->second.empty()) {
    return nullptr;
  }
  auto stream = std::move(it->second.back());
  it->second.pop_back();
  return stream;
}

void HttpClient::release_connection(const std::string& key,
                                    std::unique_ptr<net::ByteStream> stream) {
  if (!stream || !stream->valid()) {
    return;
  }
  std::lock_guard<std::mutex> lock(pool_mutex_);
  auto& list = idle_connections_[key];
  if (list.size() >= options_.max_idle_connections_per_host) {
    stream->close();
    return;
  }
  list.push_back(std::move(stream));
}

void HttpClient::close_idle_connections() {
  std::lock_guard<std::mutex> lock(pool_mutex_);
  for (auto& [key, list] : idle_connections_) {
    (void)key;
    for (auto& stream : list) {
      if (stream) {
        stream->close();
      }
    }
  }
  idle_connections_.clear();
}

HttpResponse HttpClient::perform(const HttpRequest& request, std::string_view scheme,
                                 std::string_view host, const std::string& key,
                                 const net::InetAddress& address) {
  net::sockets::ensure_winsock();
  auto serialized = serialize(request);
  if (!serialized) {
    throw std::system_error(serialized.error().code(), serialized.error().message());
  }
  const std::string wire = std::move(*serialized);

  for (int attempt = 0; attempt < 2; ++attempt) {
    std::unique_ptr<net::ByteStream> stream = acquire_connection(key);
    const bool reused = stream != nullptr;
    bool received_any = false;

    try {
      if (!stream) {
        if (options_.transport_factory) {
          auto created = options_.transport_factory(scheme, host, address,
                                                    options_.connect_timeout);
          if (!created) {
            throw std::system_error(created.error().code(),
                                    created.error().message());
          }
          stream = std::move(*created);
        } else {
          auto connected = net::TcpStream::connect(address, options_.connect_timeout);
          if (!connected) {
            throw std::system_error(connected.error().code(),
                                    connected.error().message());
          }
          stream = std::make_unique<net::TcpStream>(std::move(*connected));
        }
        if (!stream || !stream->valid()) {
          throw std::system_error(
              cppkit::make_error_code(cppkit::errc::k_closed),
              "HTTP transport did not produce a valid stream");
        }
        stream->set_timeout(options_.read_timeout);
      }

      auto written = stream->write_all(wire);
      if (!written) {
        throw std::system_error(written.error().code(), written.error().message());
      }

      HttpParser parser(HttpParser::Mode::k_response,
                        ParseLimits{options_.max_header_bytes, options_.max_body_bytes});
      parser.set_expect_no_body(request.method == Method::k_head);
      char buffer[64 * 1024];

      while (true) {
        auto read = stream->read(buffer, sizeof(buffer));
        if (!read) {
          throw std::system_error(read.error().code(), read.error().message());
        }
        if (*read > 0) {
          received_any = true;
          const ParseState state =
              parser.feed(std::string_view(buffer, *read));
          if (state == ParseState::k_complete) {
            HttpResponse response = parser.take_response();
            if (response.keep_alive && parser.buffered_bytes() == 0) {
              release_connection(key, std::move(stream));
            } else if (stream) {
              stream->close();
            }
            return response;
          }
          if (state == ParseState::k_error) {
            const ParseError* error = parser.parse_error();
            throw std::system_error(
                cppkit::make_error_code(cppkit::errc::k_protocol),
                "HTTP response parse error: " +
                    (error != nullptr ? error->detail : std::string()));
          }
          continue;
        }

        const ParseState state = parser.finish_eof();
        if (state == ParseState::k_complete) {
          HttpResponse response = parser.take_response();
          if (stream) {
            stream->close();
          }
          return response;
        }
        const ParseError* error = parser.parse_error();
        throw std::system_error(
            cppkit::make_error_code(cppkit::errc::k_protocol),
            "HTTP response ended unexpectedly: " +
                (error != nullptr ? error->detail : std::string()));
      }
    } catch (...) {
      if (stream) {
        stream->close();
      }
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

}  // namespace cppkit::http
