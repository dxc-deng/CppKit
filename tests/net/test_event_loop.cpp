#include "TestHarness.h"

#include <cppkit/net/EventLoop.h>
#include <cppkit/net/EventLoopThread.h>
#include <cppkit/net/EventLoopThreadPool.h>
#include <cppkit/net/Poller.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using cppkit::net::EventLoop;
using cppkit::net::EventLoopThread;
using cppkit::net::EventLoopThreadPool;

namespace {

template <typename T>
T await_future(std::future<T>& future, const char* what,
              std::chrono::milliseconds timeout = 5s) {
  if (future.wait_for(timeout) != std::future_status::ready) {
    throw std::runtime_error(std::string("timeout waiting for ") + what);
  }
  return future.get();
}

}  // namespace

TEST(EventLoop, UsesConfiguredPollerBackend) {
#ifdef CPPKIT_NET_POLLER_SELECT
  EXPECT_EQ(std::string(cppkit::net::Poller::backend_name()), std::string("select"));
#else
  EXPECT_EQ(std::string(cppkit::net::Poller::backend_name()), std::string("epoll"));
#endif
}

TEST(EventLoop, RunInLoopSameThread) {
  EventLoop loop;
  bool called = false;
  loop.run_in_loop([&] {
    called = true;
    EXPECT_TRUE(loop.is_in_loop_thread());
  });
  EXPECT_TRUE(called);
}

TEST(EventLoop, RunAfterQuitsLoop) {
  EventLoop loop;
  bool fired = false;
  loop.run_after(20ms, [&] {
    fired = true;
    loop.quit();
  });
  loop.loop();
  EXPECT_TRUE(fired);
}

TEST(EventLoop, CrossThreadRunInLoopAndQuit) {
  EventLoop loop;
  std::atomic<bool> ran_in_loop{false};

  std::thread thread([&] {
    std::this_thread::sleep_for(20ms);
    loop.run_in_loop([&] {
      EXPECT_TRUE(loop.is_in_loop_thread());
      ran_in_loop.store(true);
      loop.quit();
    });
  });

  loop.loop();
  thread.join();
  EXPECT_TRUE(ran_in_loop.load());
}

TEST(EventLoop, TimerOrderingAndCancel) {
  EventLoop loop;
  std::vector<int> order;

  auto canceled = loop.run_after(30ms, [&] { order.push_back(1); });
  canceled.cancel();
  loop.run_after(20ms, [&] { order.push_back(2); });
  loop.run_after(10ms, [&] { order.push_back(3); });
  loop.run_after(100ms, [&] { loop.quit(); });

  loop.loop();
  EXPECT_EQ(order.size(), size_t{2});
  EXPECT_EQ(order[0], 3);
  EXPECT_EQ(order[1], 2);
}

TEST(EventLoop, RunEveryAndCancel) {
  EventLoop loop;
  int count = 0;
  cppkit::net::TimerId id;

  id = loop.run_every(20ms, [&] {
    ++count;
    if (count == 3) {
      id.cancel();
      loop.quit();
    }
  });

  loop.loop();
  EXPECT_EQ(count, 3);
}

TEST(EventLoop, MoveOnlyCallbacks) {
  EventLoop loop;
  std::atomic<bool> functor_ran{false};
  std::atomic<bool> timer_ran{false};

  loop.run_in_loop([token = std::make_unique<int>(7), &functor_ran] {
    functor_ran.store(*token == 7);
  });

  loop.run_after(10ms, [token = std::make_unique<int>(9), &timer_ran] {
    timer_ran.store(*token == 9);
  });
  loop.run_after(30ms, [&] { loop.quit(); });

  loop.loop();

  EXPECT_TRUE(functor_ran.load());
  EXPECT_TRUE(timer_ran.load());
}

TEST(EventLoop, CrossThreadTimerCancel) {
  EventLoop loop;
  std::atomic<bool> fired{false};
  cppkit::net::TimerId timer = loop.run_after(200ms, [&] { fired.store(true); });

  std::thread canceller([&] { timer.cancel(); });
  canceller.join();

  loop.run_after(50ms, [&] { loop.quit(); });
  loop.loop();

  EXPECT_FALSE(fired.load());
}

TEST(EventLoop, RunAtAbsoluteTime) {
  EventLoop loop;
  bool fired = false;
  const auto deadline = std::chrono::steady_clock::now() + 20ms;
  loop.run_at(deadline, [&] {
    fired = true;
    loop.quit();
  });
  loop.loop();
  EXPECT_TRUE(fired);
}

TEST(EventLoopThread, RunsLoopOnAnotherThread) {
  EventLoopThread thread({}, "loop-test");
  EventLoop* loop = thread.start_loop().value();
  EXPECT_TRUE(loop != nullptr);

  std::promise<std::thread::id> promise;
  auto future = promise.get_future();
  loop->run_in_loop([&] { promise.set_value(std::this_thread::get_id()); });

  const std::thread::id loop_thread_id = await_future(future, "loop thread id");
  EXPECT_TRUE(loop_thread_id != std::this_thread::get_id());
}

TEST(EventLoopThreadPool, RoundRobin) {
  EventLoop base_loop;
  EventLoopThreadPool pool(&base_loop, "pool-test");
  pool.set_thread_num(2);
  pool.start();

  EventLoop* first = pool.get_next_loop();
  EventLoop* second = pool.get_next_loop();
  EventLoop* third = pool.get_next_loop();

  EXPECT_TRUE(first != nullptr);
  EXPECT_TRUE(second != nullptr);
  EXPECT_TRUE(first != second);
  EXPECT_EQ(first, third);
  EXPECT_EQ(pool.get_all_loops().size(), size_t{2});
}

TEST(EventLoopThreadPool, ZeroThreadsUsesBaseLoop) {
  EventLoop base_loop;
  EventLoopThreadPool pool(&base_loop, "pool-empty");
  pool.start();
  EXPECT_EQ(pool.get_next_loop(), &base_loop);
}