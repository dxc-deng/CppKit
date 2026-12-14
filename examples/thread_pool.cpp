#include <cppkit/ThreadPool.h>

#include <chrono>
#include <iostream>

using namespace std::chrono_literals;

int main() {
  cppkit::ThreadPool::Options options;
  options.thread_count = 4;
  options.queue_capacity = 1024;
  options.name = "cppkit-example";

  cppkit::ThreadPool pool(options);

  auto future = pool.submit([](int value) { return value * 2; }, 21);
  if (!future) {
    std::cerr << "submit failed: " << future.error().message() << '\n';
    return 1;
  }
  std::cout << "submit result: " << future->get() << '\n';

  for (int i = 0; i < 5; ++i) {
    pool.post([i] { std::cout << "posted task " << i << '\n'; });
  }

  pool.wait_idle();
  pool.shutdown();
  return 0;
}
