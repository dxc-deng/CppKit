#include <cppkit/http/HttpTypes.h>

#include <algorithm>
#include <cctype>

namespace cppkit::http {

std::string_view method_name(Method method) {
  switch (method) {
    case Method::k_get:
      return "GET";
    case Method::k_head:
      return "HEAD";
    case Method::k_post:
      return "POST";
    case Method::k_put:
      return "PUT";
    case Method::k_delete:
      return "DELETE";
    case Method::k_patch:
      return "PATCH";
    case Method::k_options:
      return "OPTIONS";
    case Method::k_connect:
      return "CONNECT";
    case Method::k_trace:
      return "TRACE";
    case Method::k_unknown:
      return "UNKNOWN";
  }
  return "UNKNOWN";
}

Method method_from_string(std::string_view name) {
  if (iequals(name, "GET")) return Method::k_get;
  if (iequals(name, "HEAD")) return Method::k_head;
  if (iequals(name, "POST")) return Method::k_post;
  if (iequals(name, "PUT")) return Method::k_put;
  if (iequals(name, "DELETE")) return Method::k_delete;
  if (iequals(name, "PATCH")) return Method::k_patch;
  if (iequals(name, "OPTIONS")) return Method::k_options;
  if (iequals(name, "CONNECT")) return Method::k_connect;
  if (iequals(name, "TRACE")) return Method::k_trace;
  return Method::k_unknown;
}

std::string_view version_name(Version version) {
  switch (version) {
    case Version::k_http_10:
      return "HTTP/1.0";
    case Version::k_http_11:
      return "HTTP/1.1";
    case Version::k_unknown:
      return "HTTP/1.1";
  }
  return "HTTP/1.1";
}

Version version_from_string(std::string_view version) {
  if (version == "HTTP/1.0") return Version::k_http_10;
  if (version == "HTTP/1.1") return Version::k_http_11;
  return Version::k_unknown;
}

std::string_view status_text(int status) {
  switch (status) {
    case 100: return "Continue";
    case 101: return "Switching Protocols";
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 206: return "Partial Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 414: return "URI Too Long";
    case 415: return "Unsupported Media Type";
    case 426: return "Upgrade Required";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 505: return "HTTP Version Not Supported";
    default: return "Unknown";
  }
}

bool iequals(std::string_view lhs, std::string_view rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (std::size_t i = 0; i < lhs.size(); ++i) {
    const auto left = static_cast<unsigned char>(lhs[i]);
    const auto right = static_cast<unsigned char>(rhs[i]);
    if (std::tolower(left) != std::tolower(right)) {
      return false;
    }
  }
  return true;
}

std::string trim(std::string_view text) {
  std::size_t begin = 0;
  while (begin < text.size() &&
         std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
    ++begin;
  }
  std::size_t end = text.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
    --end;
  }
  return std::string(text.substr(begin, end - begin));
}

void HttpHeaders::set(std::string name, std::string value) {
  for (auto& entry : entries_) {
    if (iequals(entry.first, name)) {
      entry.second = std::move(value);
      return;
    }
  }
  entries_.emplace_back(std::move(name), std::move(value));
}

void HttpHeaders::add(std::string name, std::string value) {
  entries_.emplace_back(std::move(name), std::move(value));
}

const std::string* HttpHeaders::find(std::string_view name) const {
  for (const auto& entry : entries_) {
    if (iequals(entry.first, name)) {
      return &entry.second;
    }
  }
  return nullptr;
}

std::string HttpHeaders::get(std::string_view name, std::string_view fallback) const {
  const std::string* value = find(name);
  return value != nullptr ? *value : std::string(fallback);
}

bool HttpHeaders::contains(std::string_view name) const { return find(name) != nullptr; }

bool HttpHeaders::erase(std::string_view name) {
  const auto it = std::find_if(entries_.begin(), entries_.end(),
                               [name](const auto& entry) { return iequals(entry.first, name); });
  if (it == entries_.end()) {
    return false;
  }
  entries_.erase(it);
  return true;
}

std::string HttpRequest::path() const {
  const std::size_t separator = target.find('?');
  return separator == std::string::npos ? target : target.substr(0, separator);
}

std::string HttpRequest::query() const {
  const std::size_t separator = target.find('?');
  return separator == std::string::npos ? std::string() : target.substr(separator + 1);
}

const std::string* HttpRequest::find_param(std::string_view name) const {
  const auto it = path_params.find(name);
  return it == path_params.end() ? nullptr : &it->second;
}

std::string HttpRequest::param(std::string_view name,
                               std::string_view fallback) const {
  const std::string* value = find_param(name);
  return value != nullptr ? *value : std::string(fallback);
}

}  // namespace cppkit::http
