#pragma once

#include <cppkit/container/SmallVector.h>

#include <cstddef>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace cppkit::http {

enum class Method {
  k_get,
  k_head,
  k_post,
  k_put,
  k_delete,
  k_patch,
  k_options,
  k_connect,
  k_trace,
  k_unknown,
};

enum class Version {
  k_http_10,
  k_http_11,
  k_unknown,
};

std::string_view method_name(Method method);
Method method_from_string(std::string_view name);
std::string_view version_name(Version version);
Version version_from_string(std::string_view version);
std::string_view status_text(int status);

bool iequals(std::string_view lhs, std::string_view rhs);
std::string trim(std::string_view text);

class HttpHeaders {
 public:
  void set(std::string name, std::string value);
  void add(std::string name, std::string value);
  const std::string* find(std::string_view name) const;
  std::string get(std::string_view name, std::string_view fallback = {}) const;
  bool contains(std::string_view name) const;
  bool erase(std::string_view name);
  bool empty() const noexcept { return entries_.empty(); }
  std::span<const std::pair<std::string, std::string>> entries() const noexcept {
    return {entries_.data(), entries_.size()};
  }

 private:
  container::SmallVector<std::pair<std::string, std::string>, 4> entries_;
};

struct HttpRequest {
  Method method = Method::k_get;
  std::string target = "/";
  Version version = Version::k_http_11;
  HttpHeaders headers;
  std::string body;
  bool keep_alive = true;
  std::map<std::string, std::string, std::less<>> path_params;

  std::string path() const;
  std::string query() const;
  const std::string* find_param(std::string_view name) const;
  std::string param(std::string_view name, std::string_view fallback = {}) const;
};

struct HttpResponse {
  Version version = Version::k_http_11;
  int status = 200;
  HttpHeaders headers;
  std::string body;
  bool keep_alive = false;

  std::string reason() const { return std::string(status_text(status)); }
};

}  // namespace cppkit::http
