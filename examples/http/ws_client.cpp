#include <cppkit/http/WebSocketClient.h>

#include <iostream>
#include <string>

int main() {
  cppkit::http::WebSocketClient client;
  auto connected = client.connect("ws://127.0.0.1:8090/ws");
  if (!connected) {
    std::cerr << "connect failed: " << connected.error().message() << '\n';
    return 1;
  }

  auto sent = client.send_text("hello websocket");
  if (!sent) {
    std::cerr << "send failed: " << sent.error().message() << '\n';
    return 1;
  }

  auto received = client.receive();
  if (!received) {
    std::cerr << "receive failed: " << received.error().message() << '\n';
    return 1;
  }
  if (received->has_value()) {
    std::cout << "received: " << received->value().data << '\n';
  }

  client.close();
}
