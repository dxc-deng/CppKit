#pragma once

#include <cppkit/http/HttpTypes.h>

#include <string>

namespace cppkit::http {

std::string serialize(const HttpRequest& request);

// include_body=false is used for HEAD responses; Content-Length still reflects
// the body size.
std::string serialize(const HttpResponse& response, bool include_body = true);

}  // namespace cppkit::http
