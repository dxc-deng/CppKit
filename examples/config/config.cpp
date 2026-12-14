#include <cppkit/config/Config.h>

#include <chrono>
#include <iostream>
#include <string>

using namespace std::chrono_literals;

int main(int argc, char** argv) {
  const std::string path = argc > 1 ? argv[1] : "app.ini";
  auto loaded = cppkit::config::Config::load(path);
  if (!loaded) {
    std::cerr << "load failed: " << loaded.error().message() << '\n';
    return 1;
  }

  const cppkit::config::Config& config = *loaded;
  const auto host = config.get_or<std::string>("server.host", "127.0.0.1");
  const auto port = config.get_or<int>("server.port", 8080);
  const auto timeout =
      config.get_or<std::chrono::milliseconds>("server.timeout", 5s);
  const auto max_body = config.get_size("server.max_body");

  std::cout << "host=" << host << " port=" << port
            << " timeout_ms=" << timeout.count() << '\n';
  if (max_body) {
    std::cout << "max_body=" << *max_body << '\n';
  }

  for (const std::string& key : config.keys()) {
    const auto value = config.get_string(key);
    if (value) {
      std::cout << key << " = " << *value << '\n';
    }
  }

  for (const std::string& section : config.sections()) {
    std::cout << '[' << section << "]\n";
    for (const std::string& key : config.keys(section)) {
      const auto value = config.get_string(section, key);
      if (value) {
        std::cout << "  " << key << " = " << *value << '\n';
      }
    }
  }
  return 0;
}
