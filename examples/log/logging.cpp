#include <cppkit/log/Logging.h>

#include <memory>

int main() {
  auto console = std::make_shared<cppkit::log::ConsoleSink>();
  auto file = std::make_shared<cppkit::log::AsyncSink>(
      std::make_shared<cppkit::log::RotatingFileSink>("logs/cppkit.log", 64 * 1024, 3), 4096,
      cppkit::log::OverflowPolicy::k_block);

  auto logger = cppkit::log::create_logger("example", {console, file},
                                           cppkit::log::LogLevel::k_debug);
  cppkit::log::set_default_logger(logger);

  logger->info("CppKit logging example started");
  logger->debug("debug messages are enabled");
  for (int i = 0; i < 5; ++i) {
    logger->info("tick {}", i);
  }

  logger->info("format API and async file sink are working");

  cppkit::log::flush_all();
  cppkit::log::shutdown();
  return 0;
}
