#include <cppkit/log/Logger.h>
#include <cppkit/net/EventLoop.h>
#include <cppkit/net/TimerId.h>

#include <chrono>

using namespace std::chrono_literals;

int main() {
  cppkit::net::EventLoop loop;
  int ticks = 0;
  cppkit::net::TimerId timer;

  timer = loop.run_every(500ms, [&] {
    ++ticks;
    cppkit::log::info("tick {}", ticks);
    if (ticks == 5) {
      timer.cancel();
      loop.quit();
    }
  });

  loop.loop();
  cppkit::log::info("timer example finished");
  return 0;
}