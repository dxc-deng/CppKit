#pragma once

#include <cppkit/http/HttpClient.h>
#include <cppkit/tls/Tls.h>

namespace cppkit::tls {

// Creates an HttpClient transport that handles http:// with plain TCP and
// https:// with the given TLS context. The context must outlive the client.
http::HttpClientTransportFactory make_http_transport_factory(Context& context);

}  // namespace cppkit::tls
