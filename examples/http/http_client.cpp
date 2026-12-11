#include <cppkit/http/HttpClient.h>

#include <iostream>

int main() {
  cppkit::http::HttpClient client;
  const auto response = client.get("http://127.0.0.1:8080/hello");
  std::cout << "status: " << response.status << '\n';
  std::cout << response.body;
  return response.status == 200 ? 0 : 1;
}
