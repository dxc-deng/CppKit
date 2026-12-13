#include <cppkit/http/WebSocketClient.h>

#include <iostream>
#include <string>

int main() {
  cppkit::http::WebSocketClient client;
  client.connect("ws://127.0.0.1:8090/ws");

  client.send_text("hello websocket");
  auto message = client.receive();
  if (message) {
    std::cout << "received: " << message->data << '\n';
  }

  client.close();
}
