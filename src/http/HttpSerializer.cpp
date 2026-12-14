#include <cppkit/http/HttpSerializer.h>

#include <stdexcept>
#include <string>

namespace cppkit::http {
namespace {

void validate_header(const std::string& name, const std::string& value) {
  if (name.empty() || name.find_first_of("\r\n:") != std::string::npos ||
      value.find_first_of("\r\n") != std::string::npos) {
    throw std::invalid_argument("invalid HTTP header");
  }
}

void append_headers(std::string& output, const HttpHeaders& headers) {
  for (const auto& [name, value] : headers.entries()) {
    validate_header(name, value);
    output += name;
    output += ": ";
    output += value;
    output += "\r\n";
  }
}

bool body_forbidden(int status) {
  return status < 200 || status == 204 || status == 304;
}

}  // namespace

std::string serialize_impl(const HttpRequest& request) {
  std::string output;
  output.reserve(256 + request.body.size());

  output += method_name(request.method);
  output += ' ';
  output += request.target;
  output += ' ';
  output += version_name(request.version);
  output += "\r\n";

  append_headers(output, request.headers);

  if (!request.headers.contains("Content-Length") &&
      !request.headers.contains("Transfer-Encoding")) {
    if (!request.body.empty() || request.method == Method::k_post ||
        request.method == Method::k_put || request.method == Method::k_patch) {
      output += "Content-Length: ";
      output += std::to_string(request.body.size());
      output += "\r\n";
    }
  }

  if (!request.headers.contains("Connection")) {
    if (!request.keep_alive) {
      output += "Connection: close\r\n";
    } else if (request.version == Version::k_http_10) {
      output += "Connection: keep-alive\r\n";
    }
  }

  output += "\r\n";
  output += request.body;
  return output;
}

std::string serialize_impl(const HttpResponse& response, bool include_body) {
  std::string output;
  output.reserve(256 + response.body.size());

  output += version_name(response.version);
  output += ' ';
  output += std::to_string(response.status);
  output += ' ';
  output += response.reason();
  output += "\r\n";

  append_headers(output, response.headers);

  const bool forbidden = body_forbidden(response.status);
  if (!forbidden && !response.headers.contains("Content-Length") &&
      !response.headers.contains("Transfer-Encoding")) {
    output += "Content-Length: ";
    output += std::to_string(response.body.size());
    output += "\r\n";
  }

  if (!response.headers.contains("Connection")) {
    if (!response.keep_alive) {
      output += "Connection: close\r\n";
    } else if (response.version == Version::k_http_10) {
      output += "Connection: keep-alive\r\n";
    }
  }

  output += "\r\n";
  if (include_body && !forbidden) {
    output += response.body;
  }
  return output;
}

Result<std::string> serialize(const HttpRequest& request) {
  try {
    return serialize_impl(request);
  } catch (const std::invalid_argument& error) {
    return cppkit::fail(cppkit::errc::k_protocol, error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

Result<std::string> serialize(const HttpResponse& response, bool include_body) {
  try {
    return serialize_impl(response, include_body);
  } catch (const std::invalid_argument& error) {
    return cppkit::fail(cppkit::errc::k_protocol, error.what());
  } catch (const std::exception& error) {
    return cppkit::fail(cppkit::errc::k_unknown, error.what());
  }
}

}  // namespace cppkit::http
