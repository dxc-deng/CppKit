#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>

namespace cppkit::net {

class Buffer;
class EventLoop;
class TcpConnection;

using TcpConnectionPtr = std::shared_ptr<TcpConnection>;
using ReceiveTime = std::chrono::system_clock::time_point;

// Timer callbacks are move-only, so they can capture unique ownership.
using TimerCallback = std::move_only_function<void()>;

// These callbacks are copied into each TcpConnection, so they remain copyable.
using ThreadInitCallback = std::function<void(EventLoop*)>;
using ConnectionCallback = std::function<void(const TcpConnectionPtr&)>;
using MessageCallback = std::function<void(const TcpConnectionPtr&, Buffer*, ReceiveTime)>;
using WriteCompleteCallback = std::function<void(const TcpConnectionPtr&)>;
using HighWaterMarkCallback = std::function<void(const TcpConnectionPtr&, size_t)>;
using LowWaterMarkCallback = std::function<void(const TcpConnectionPtr&, size_t)>;
using CloseCallback = std::function<void(const TcpConnectionPtr&)>;

}  // namespace cppkit::net