#include <cppkit/http/HttpClient.h>

#include <iostream>

int main() {
  cppkit::http::HttpClient client;
  auto response = client.get("http://127.0.0.1:8080/hello");
  if (!response) {
    std::cerr << "request failed: " << response.error().message() << '\n';
    return 1;
  }
  std::cout << "status: " << response->status << '\n';
  std::cout << response->body;
  return response->status == 200 ? 0 : 1;
}
