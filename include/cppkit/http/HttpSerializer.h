#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/HttpTypes.h>

#include <string>

namespace cppkit::http {

std::string serialize(const HttpRequest& request);
Result<std::string> try_serialize(const HttpRequest& request);

// include_body=false is used for HEAD responses; Content-Length still reflects
// the body size.
std::string serialize(const HttpResponse& response, bool include_body = true);
Result<std::string> try_serialize(const HttpResponse& response, bool include_body = true);

}  // namespace cppkit::http
