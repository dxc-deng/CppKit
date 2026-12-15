#pragma once

#include <cppkit/http/WebSocketClient.h>
#include <cppkit/tls/Tls.h>

namespace cppkit::tls {

// Creates a WebSocket client transport that handles ws:// with plain TCP and
// wss:// with the given TLS context. The context must outlive the client.
net::ByteStreamTransportFactory make_websocket_transport_factory(Context& context);

}  // namespace cppkit::tls
