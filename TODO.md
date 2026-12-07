# CppKit 待办清单

## Net — evpp 风格易用性与生命周期（已完成）

- `TcpServer::Options`：`thread_num`、`reuse_port`、`backlog`。
- `TcpServer::start()` 返回 `bool`，新增 `stop()`、`running()`。
- `stop()` 会停止 accept、在各自 IO loop 上关闭活跃连接、停止并 join IO 线程池。
- 析构仍在运行的 `TcpServer` 会自动执行关闭。
- `Acceptor::stop()`、`EventLoopThread::stop()`、`EventLoopThreadPool::stop()`。
- `CoroServer::stop()`。
- 修复 `CoroServer` 协程 handler 闭包生命周期（handler 现在由协程持有的
  `shared_ptr` 保活）。
- 新增生命周期测试：带活跃连接 stop、重复 stop、未 start stop、析构自动 stop、
  coroutine handler 关闭。

## Net — 可移植 poller 抽象（已完成）

- 新增 `Platform.h`：统一 POSIX/Winsock 头文件，提供 `socket_t`、
  `k_invalid_socket` 和 `io_size`。
- `SocketsOps` 增加可移植错误助手：`last_error`、`is_would_block`、
  `is_in_progress`、`is_connection_reset`、`error_message` 等，以及
  `close`/`receive`/`ensure_winsock`。
- 新增 `SelectPoller`，实现现有 `Poller` 接口；Windows 上作为默认后端。
- 新增 `CPPKIT_NET_POLLER=epoll|select` 构建选项和 `select` preset。
- eventfd 唤醒替换为通用 socket 唤醒对：POSIX 使用 `socketpair`，Windows 使用
  回环 TCP 连接。
- `TimerQueue` 去掉 timerfd，改为定时器有序表 + poll 超时，平台无关。
- `Channel::events_to_string` 改为按已知事件标志输出，兼容 Winsock 的事件位值。
- 新增测试断言实际编译进的 poller 后端；`select` 与 `epoll` 均跑完整测试套件。

### Windows 平台支持（已完成）

- [x] CMake 支持 Linux/Windows，按平台选择源文件并链接 `ws2_32`；新增
  `windows` preset 以及 MSVC `/utf-8`、`/W4`、ASan 配置。
- [x] 新增 `src/common/PlatformUtil.h`：线程 ID、线程名和进程 ID 的
  POSIX/Windows 统一实现。
- [x] `ThreadPool`、`Logger`、`EventLoopThread` 使用跨平台线程命名
  （`SetThreadDescription` / `pthread_setname_np`）。
- [x] `Formatter` 使用 `localtime_s`；`ConsoleSink` 使用 `_isatty` 并开启
  `ENABLE_VIRTUAL_TERMINAL_PROCESSING`。
- [x] net 错误日志统一使用 `sockets::error_message`。
- [x] 测试适配：`getpid`、`pipe`（改为 socket pair）、socket `close`、
  Windows 连接失败延迟、`system_clock` 精度差异。
- [x] Windows CI（MSVC Release）；Windows MSVC Debug/Release、ASan、
  安装和 package consumer 均已验证。
- [ ] 可选：IOCP 后端（暂缓，select 已可用）。

## Net — 连接超时与发送背压（已完成）

- `TcpServer::Options` 新增 `read_timeout`、`idle_timeout`、`write_timeout`、
  `max_output_buffer_size` 和 `send_buffer_size`。
- `TcpConnection` 增加三类定时器：
  - idle：一段时间内没有读写进展；
  - read：收到请求首字节后，应用未在期限内消费完输入；
  - write：输出缓冲未在期限内排空。
- 输出缓冲默认硬上限 64 MiB，超限关闭连接；`0` 表示不限制。
- `TcpServer` 暴露高水位/低水位回调，`TcpConnection` 增加低水位回调。
- `SocketsOps` 增加 `set_send_buffer_size`。
- 新增测试覆盖 idle/read/write 超时、输出上限和低水位回调。

## Net — 自动重连（已完成）

- `TcpClient::set_auto_reconnect(enabled, delay, max_attempts)`。
- 已建立连接关闭后按延迟重新连接；连接尝试失败时也会继续重试。
- `max_attempts` 统计自上次显式 `connect()` 以来的重连次数：
  `< 0` 无限，`0` 禁用。
- 显式 `disconnect()` 会取消重连定时器并停止重连。
- 新增测试：对端关闭后重连、显式 disconnect 不重连、达到最大次数后停止。

## Net 后续工作

- [ ] IPv6、异步 DNS、UDP、Unix domain socket、TLS。
- [ ] accept/connection/队列指标。
- [ ] HTTP/WebSocket 协议层（可基于现有 TCP 层实现）。

## 通用线程池 — 后续工作

- [ ] P1：动态扩缩容，以及队列容量的可观测接口。
- [ ] P1：提交后取消（任务开始执行前从队列中移除）。
- [ ] P1：可选任务优先级 / FIFO 与 LIFO 策略。
- [ ] P2：worker 之间的 work stealing。
- [ ] P2：线程池指标（队列长度、活跃 worker、完成/拒绝任务数）。
- [ ] P2：线程池内的延迟任务 / deadline 调度。

## Coro P0 — 已完成

- 基于 `std::stop_token` 的取消机制，覆盖 `Task`、`spawn`、`sleep_for`、
  `Channel`、`AsyncMutex`、`Semaphore`、`CoroConnection::read/write` 和
  `CoroClient::connect`。
- `spawn` 返回 `TaskHandle<T>`，支持 `cancel()`、`done()` 和阻塞 `join()`。
- `sync_wait(runtime, task)`，用于独立 Runtime 的同步等待。
- Runtime 停止语义：
  - `ThreadPoolRuntime::request_stop()` 取消挂起 Task 并清理 timer。
  - `Runtime::post()` 返回 `bool`。
  - 异步原语会把 `Runtime::stop_token()` 与 Task token 组合使用。
- 取消时从等待队列移除 waiter；awaiter 销毁时安全放弃等待。
- 测试覆盖：取消、嵌套取消、Channel/Mutex/Semaphore waiter、Runtime 停止、
  并发取消压力、net 读取消。

## P1 — 易用性与完整性

已完成：

- [x] `AsyncMutex::try_lock` 与 `AsyncLockGuard`。
- [x] `Semaphore::try_acquire()`、`count()`、`capacity()`。
- [x] `Channel::try_send()` / `try_receive()` / `size()` / `capacity()` /
  `empty()`。
- [x] 新增对应的协程原语测试。

待完成：

- [ ] `Channel::close(error)`，支持带类型的关闭原因，而不只是 `ChannelClosed`。
- [ ] `when_any`，以及变参形式 `when_all(t1, t2, ...)`。
- [ ] `when_all` 支持 `Task<T>` 返回值聚合。
- [ ] `Scope` 取消，以及父 token 向子任务传播。
- [ ] 允许对左值 `Task` 直接 `co_await task`（当前需要 `std::move(task)`）。
- [ ] 基于取消机制的 `with_timeout()` / `race()` 组合器。
- [ ] 让 `TaskHandle` 支持 `co_await handle`，而不只是 `join()`。
- [ ] 补充 CoroClient 连接取消测试和 EventLoop `request_stop` 测试。

## P2 — 进阶

- [ ] Generator / async generator / `yield`。
- [ ] 多 Channel 的 `select`。
- [ ] Work-stealing Runtime，以及可选的 strand/executor 亲和性。
- [ ] 协程帧 allocator 定制。
- [ ] 取消路径 fuzz 测试和长时间压力测试。
- [ ] 如果 net 继续变大，考虑将其拆分为独立库。
  该事项暂缓：`EventLoop` 继承自 `coro::Runtime`，拆分需要修改公共 API。
