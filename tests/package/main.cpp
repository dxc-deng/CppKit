#include <cppkit/Version.h>
#include <cppkit/config/Config.h>
#include <cppkit/container/SlotMap.h>
#include <cppkit/container/SmallVector.h>
#include <cppkit/coro/Task.h>
#include <cppkit/coro/ThreadPoolRuntime.h>
#include <cppkit/log/Logging.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/ThreadPool.h>

#include <memory>

namespace {

cppkit::coro::Task<int> answer() { co_return 42; }

}  // namespace

int main() {
  auto console = std::make_shared<cppkit::log::ConsoleSink>();
  auto logger = cppkit::log::create_logger("package-consumer", {console},
                                           cppkit::log::LogLevel::k_info);
  logger->set_pattern("%l %v");
  cppkit::log::set_default_logger(logger);

  cppkit::ThreadPool pool(2);
  auto pool_result = pool.submit([](int value) { return value * 2; }, 21);
  if (!pool_result) {
    return 1;
  }

  cppkit::coro::ThreadPoolRuntime runtime(2);
  const int coro_value = cppkit::coro::sync_wait(runtime, answer());
  const int thread_value = pool_result->get();
  pool.shutdown();

  cppkit::container::SmallVector<int, 4> values;
  values.push_back(coro_value);
  values.push_back(thread_value);

  cppkit::container::SlotMap<int> slots;
  auto key = slots.insert(values[0]);
  const bool containers_ok =
      values.size() == 2 && slots.try_get(key) != nullptr && *slots.try_get(key) == 42;

  auto config = cppkit::config::Config::parse("answer = 42\n", "package.ini");
  const bool config_ok = config && config->get<int>("answer").value_or(0) == 42;

  logger->info("CppKit package consumer OK (version {}, coro {}, thread {})",
               cppkit::version_string(), coro_value, thread_value);

  cppkit::net::EventLoop loop;
  (void)loop;

  cppkit::log::shutdown();
  return coro_value == 42 && thread_value == 42 && containers_ok && config_ok ? 0
                                                                            : 1;
}
