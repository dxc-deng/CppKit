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

## Net — IPv6 与异步 DNS（已完成）

- `InetAddress` 改为 `sockaddr_storage`，支持 IPv4/IPv6 字面量、`family()`、
  `length()` 和 IPv6 的 `[addr]:port` 格式。
- `resolve()` 使用 `AF_UNSPEC` 的 `getaddrinfo`；`resolve_async()` 把解析放到
  `ThreadPool`。
- Socket 创建、bind/connect/accept、getsockname/getpeername 全部按地址族和
  实际地址长度工作。
- 新增 IPv6 构造、相等性、异步解析、IPv6 socket bind 和 IPv6 echo 测试。

## Net — UDP、Unix socket 与指标（已完成）

- `UdpSocket`：非阻塞 IPv4/IPv6 UDP，`bind`、`send_to`、`receive_from`、
  `set_broadcast`。
- `UnixAddress` / `UnixSocket`：非阻塞 AF_UNIX 流式 socket、bind/listen/
  accept/connect、收发和地址查询。
- `TcpServer::metrics()`：accepted/closed/active 连接数、收发字节数、事件循环
  待处理任务数。
- `TcpConnection` 增加 `bytes_read()` / `bytes_written()` 和字节观察器。
- 新增 UDP、IPv6 UDP、Unix socket 和服务器指标测试。

## Net 后续工作

- [ ] HTTP/2。
- [ ] WebSocket permessage-deflate。
- [ ] 异步/协程 TLS 流（当前 TLS 提供同步 `Stream` 与 EventLoop 非阻塞服务端过滤器）。

## 通用线程池 — 已完成

- [x] 动态扩缩容（`set_thread_count`）。
- [x] 队列、活跃 worker、完成/拒绝/取消指标（`ThreadPoolMetrics`）。
- [x] 提交后取消（`submit_cancellable` / `cancel`，future 抛
  `ThreadPoolCancelled`）。
- [x] 新增指标、取消、动态扩缩容测试。

### 线程池 Work Stealing（已完成）

- [x] 每个 worker 拥有独立的高/普通/低优先级队列，外部提交按线程局部游标分发。
- [x] 空闲 worker 先短自旋，再尝试从其他 worker 头部窃取，最后阻塞。
- [x] 高优先级任务在 worker 本地队列中优先于普通/低优先级。
- [x] 保留有界队列、阻塞/拒绝策略、取消、延迟任务、动态扩缩容和指标语义。
- [x] 新增“阻塞 worker 后由另一 worker 窃取”和并发 shutdown 测试。
- [x] `ThreadPoolRuntime` 自动获得 work stealing 能力。

## ThreadPool — 延迟任务与优先级（已完成）

- [x] `Priority::k_low/k_normal/k_high` 与三队列调度。
- [x] `QueuePolicy::k_fifo/k_lifo`。
- [x] `schedule_after()` / `cancel_timer()` / `submit_after()`。
- [x] 延迟任务使用独立定时器线程，按需启动。
- [x] 新增延迟、取消、优先级、LIFO 测试。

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

## Coro P1 — 已完成

- [x] `AsyncMutex::try_lock` 与 `AsyncLockGuard`。
- [x] `Semaphore::try_acquire()`、`count()`、`capacity()`。
- [x] `Channel::try_send()` / `try_receive()` / `size()` / `capacity()` /
  `empty()`。
- [x] `Channel::close(error)` 支持带类型的关闭原因。
- [x] `when_any`、`race`、变参 `when_all`、`Task<T>` 结果聚合。
- [x] `with_timeout()` 组合器。
- [x] `Scope` 取消、首个错误取消其余子任务、父 token 取消传播。
- [x] 左值 `Task` 可直接 `co_await`。
- [x] `TaskHandle` 支持 `co_await`，结果由 Runtime 投递。
- [x] 补充 CoroClient 连接取消测试；EventLoop `request_stop` 测试已有覆盖。
- [x] 新增组合器、Scope、TaskHandle、Channel 关闭原因测试。

## HTTP/1.1 — 已完成

- 增量 HTTP/1.1 请求/响应解析器：Content-Length、chunked、close-delimited
  body、keep-alive、HEAD、大小限制。
- 请求/响应序列化器，自动补齐 Content-Length/Connection，拒绝 header 注入。
- `HttpServer`：基于 `TcpServer`，精确路径路由、按方法路由、fallback、404/405、
  异常转 500、keep-alive、Date/Server 头。
- `HttpClient`：同步 HTTP/1.1 客户端，支持 GET/POST/自定义方法、IPv4/IPv6 URL、
  超时、chunked/Content-Length 响应。
- 新增解析器、序列化、server/client 集成测试。
- 示例：`examples/http/http_server.cpp`、`http_client.cpp`。

## HTTP 流式响应与连接池（已完成）

- `HttpResponseStream`：`Transfer-Encoding: chunked` 流式响应，线程安全
  `start/write/finish/close`。
- `HttpServer::add_stream_route`，流式响应结束后关闭连接。
- 流式响应 handler 可异步持有 stream 持续输出。
- `HttpClient` 增加按 host 的空闲 keep-alive 连接池，支持连接复用与失效重试。
- 新增 chunked 流式响应和连接复用测试。

## WebSocket — 已完成

- RFC 6455 握手：`Sec-WebSocket-Key`/`Accept`、版本 13、Upgrade 校验。
- 帧协议：masking、16/64 位长度、分片、text/binary、ping/pong、close。
- text 帧 UTF-8 校验、close code 校验。
- 子协议协商（服务端选择、客户端校验）。
- `WebSocketServer`：路径校验、message/open/close 回调、连接列表、自动 pong。
- `WebSocketClient`：同步 `ws://` 客户端，文本/二进制发送、阻塞接收、ping、close。
- 新增握手、帧、分片、控制帧、masking 校验和 server/client 集成测试。
- 示例：`examples/http/ws_echo_server.cpp`、`ws_client.cpp`。

## 错误模型（已完成）

- [x] 新增 `cppkit::Error`、`Result<T>`、`Status`、`cppkit_category` 和统一错误码
  `cppkit::errc`。
- [x] net：`InetAddress::resolve*` 返回 `Result`、`TcpServer::start` 返回 `Status`、
  `TcpClient` 使用 `ErrorCallback`/`ConnectCallback`、`TcpConnection::send` 返回
  `Status`、UDP/Unix socket 返回 `Result`、`EventLoopThread::start_loop` 返回
  `Result<EventLoop*>`。
- [x] http/websocket：`ParseError`、`HttpSerializer::serialize`、
  `HttpClient::get/post/request`、`HttpResponseStream::start/write/finish`、
  `WebSocketClient::connect/send_*/receive` 全部 Result-first；
  `HttpServer/WebSocketServer::start` 返回 `Status` 并支持错误回调。
- [x] coro：`TaskHandle::join_result`、`Channel::try_send/try_receive`、
  `Channel::close(Error)` 和 `ChannelClosed::error`。
- [x] ThreadPool：`post`/`submit`/`post_cancellable`/`submit_cancellable`/
  `schedule_after`/`submit_after` 全部返回 `Status`/`Result`。
- [x] log：`Logger::set_error_handler`、sink 错误上报、`FileSink::last_error`。
- [x] TcpConnection/HTTP/WebSocket/Log/ThreadPool 边界的异常防火墙。
- [x] 文档：[docs/error-model.md](docs/error-model.md)。
- [x] 移除旧抛异常接口、`try_*` 兼容包装、`int` 错误回调、字符串错误访问器和
  `0` 哨兵；`Channel::try_send/try_receive` 保留是因为 `try` 表示非阻塞语义。

## 稳定性与生命周期修复（已完成）

- [x] `HttpServer` / `WebSocketServer` 析构时先停止底层 `TcpServer`，再销毁路由表、
  连接表和 handler，避免 `TcpServer` 成员析构期间回调访问已销毁成员。
- [x] `TcpConnection` 关闭时 `shutdown(SHUT_WR)` 失败（如 Windows
  `WSAECONNABORTED`）不再抛异常，避免异常逃逸事件循环导致 `std::terminate`。
- [x] 新增“带活跃连接析构 WebSocketServer”回归测试；修正测试中依赖回调/指标
  时序的断言，以及直接对 `EventLoopThread` 裸 `EventLoop*` 调用 `quit()` 的竞争。
- [x] Linux debug 全量 60 次、HTTP 500 次；ASan/UBSan net 100 次、HTTP 50 次；
  TSan net 40 次、HTTP 50 次；Windows Debug/ASan HTTP 各 500 次压力通过。
- [x] `TcpConnection` / `Connector` 析构时若不在 loop 线程，将 Channel 注销投递回
  loop，避免跨线程更新 poller。
- [x] `TcpClient` 析构在 loop 线程清除 close callback 后再关闭连接，消除
  析构线程与 `handle_close()` 对 `std::function` 的竞态。
- [x] benchmark `--filter` 不再初始化未选中的网络基准，避免过滤运行时无谓的
  网络生命周期。

## 测试体系增强（已完成）

- [x] 新增 `coverage` preset 和 `CPPKIT_COVERAGE`，CI 使用 gcovr 生成文本、JSON、
  XML、HTML 报告并上传 artifact；当前基线约行覆盖 80%、分支覆盖 47%，门槛为
  70%/40%。
- [x] 新增 HTTP/1.x 与 WebSocket parser libFuzzer target、fuzz 文档和
  `CPPKIT_BUILD_FUZZERS`；CI 每次 push 运行 30 秒 smoke。
- [x] 新增 CI `Repeat stress` job：Debug 全量测试使用 `--schedule-random`
  重复 3 次。
- [x] 新增 nightly workflow：ASan+UBSan 重复 10 次、TSan 重复 5 次、
  parser fuzz 各 300 秒。
- [x] 新增随机取消压力测试：60 轮、每轮 8 个协程混合 sleep/Channel 操作，
  随机时刻取消并验证全部 waiter 收敛。
- [x] 新增 TCP 连接 churn 测试：40 轮连接/echo/断开，验证连接清理与指标。
- [x] 新增 HTTP 客户端测试：keep-alive 连接复用、读超时、256 KiB body 往返。
- [x] 新增 Windows ASan CI，以及 Windows 安装 + package consumer 验证。
- [x] TestHarness 增加 `EXPECT_THROW` / `EXPECT_NO_THROW`。

## 立即执行清单（已完成）

- [x] Config 增强：`Entry.source`、`ConfigStore` 多层合并、环境变量/CLI 覆盖、
  `ConfigSchema` 校验、错误定位到原始 source。
- [x] net：`Stream` / `TcpStream` / `UnixStream` / `AsyncStream` /
  `CoroConnectionStream`。
- [x] HTTP 应用层：query/urlencoded、multipart、Cookie、路径参数
  `/users/{id}`、middleware 链。
- [x] 运维：`max_connections`、`rejected_connections`、
  `stop_graceful(timeout)`、`/health`、`/ready`、`/metrics`、
  Prometheus 文本格式、`TokenBucket`。
- [x] 可选 TLS：`CppKit::tls`（`CPPKIT_WITH_TLS` 默认 OFF，
  `CPPKIT_TLS_BACKEND=openssl`），OpenSSL 客户端/服务端握手与字节流；
  Schannel 接口保留、暂未实现。
- [x] TLS 集成：新增无依赖 `net::ByteStream` / `net::ConnectionFilter`；
  `HttpClient` 支持 `https://`、`WebSocketClient` 支持 `wss://`；
  `HttpServer` / `WebSocketServer` 通过非阻塞服务端过滤器支持 HTTPS/WSS；
  证书主机名/IP 校验、keep-alive、超时、close_notify 全部贯通。
- [x] 测试与文档：新增 Stream/HTTP app/ops/ConfigStore/Schema/TLS 测试，
  以及 HTTPS/WSS 往返、超时、非法客户端、主机名校验测试；
  [docs/net-application.md](docs/net-application.md)、
  [docs/config.md](docs/config.md) 更新。

## 配置读取（已完成）

- [x] 新增 `cppkit::config::Config`：INI section/key、注释、引号、转义、BOM、
  重复键覆盖和行号诊断。
- [x] Result-first 类型读取：string/bool/整数/浮点/毫秒/大小单位，缺失键
  `k_not_found`，转换失败 `k_invalid_value`，语法错误 `k_protocol`。
- [x] 支持 `set`、`erase`、`merge`、`to_string` 和确定性遍历。
- [x] 新增 `cppkit_config_tests`、配置示例和 [docs/config.md](docs/config.md)。

## 容器扩充（M1–M5 已完成）

- [x] M1：`SmallVector<T, N>`、`RingBuffer<T>`、`IntrusiveList<T>`。
- [x] M2：`HttpHeaders` 使用 `SmallVector`，`AsyncSink` 使用 `RingBuffer`，
  `LruCache` 使用 `IntrusiveList`。
- [x] M3：`SlotMap<T>`（generation key）、`SmallFlatMap` / `SmallFlatSet`。
- [x] M4：`SpscQueue<T>` 无锁有界队列、`MpmcQueue<T>` 可关闭阻塞队列。
- [x] M5：`LruCache`、`SegmentedVector`、`DynamicBitset`。
- [x] 新增 `cppkit_container_tests`（27 个用例）和容器 benchmark。
- [x] 文档：[docs/containers.md](docs/containers.md)。

## 性能与基准（已完成）

- [x] 新增零依赖 benchmark harness 与 `bench` preset，覆盖 ThreadPool、日志、
  HTTP 解析、WebSocket 编解码、TCP echo 和协程 spawn/join。
- [x] 记录 work stealing 前后同机基线，吞吐类基准取 3 次最优值。
- [x] Work stealing 后 4/8 线程空任务吞吐提升约 1.9/3.4 倍，4 线程短 CPU 任务
  提升约 2.4 倍。
- [x] WebSocket mask 改为线程局部 RNG，64 字节帧编码从约 2.8 µs 降到约 60 ns。
- [x] 新增 `net.tcp_echo_*` 基准，当前本机 p50 约 62 µs，批量约 2.7 µs/消息。
- [ ] 继续优化单线程 submit 路径、日志异步路径和 TCP 往返延迟。

## 工程后续

- [x] 配置 git remote（`git@github.com:dxc-deng/CppKit.git`），实际触发
  Linux/Windows CI；clang job 使用 Clang 19，避免 Clang 18 将
  `__cpp_concepts` 报告为 201907L 导致 libstdc++ 隐藏 `std::expected`。
- [ ] 连接数/长时间基准（当前已有单次 echo 基准）。
- [ ] Schannel TLS 后端（接口已保留，当前仅实现 OpenSSL）。

## P2 — 进阶

- [x] 同步 `Generator<T>`：`co_yield`、惰性迭代、move-only 值和异常传播。
- [x] 协程帧 allocator 定制：`set_frame_allocator()` / `get_frame_allocator()`，
  `Task` 与 `Generator` 共用。
- [x] `AsyncGenerator<T>`：`co_await` 后 `co_yield`，支持 move-only 值和异常传播。
- [x] 多 Channel `select`：共享 waiter 注册到多个 Channel，不丢失未选中值，
  支持取消和关闭原因。
- [x] `Strand` 串行执行器：同一 Strand 的 callable FIFO 串行执行，析构等待
  drain 完成。
- [x] Work-stealing Runtime：`ThreadPoolRuntime` 复用 ThreadPool 的窃取调度。
- [x] 取消路径随机压力测试和连接 churn 长稳测试；parser fuzz、CI 重复压力和
  nightly sanitizer 压力已完成。
- [ ] 如果 net 继续变大，考虑将其拆分为独立库。
  该事项暂缓：`EventLoop` 继承自 `coro::Runtime`，拆分需要修改公共 API。
