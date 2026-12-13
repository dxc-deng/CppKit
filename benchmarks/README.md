# CppKit 基准测试

基准测试使用自定义轻量 harness，不引入第三方基准库。默认不构建，避免影响正常
编译和 CI。

## 构建与运行

```bash
cmake --preset bench
cmake --build --preset bench -j

./build/bench/benchmarks/cppkit_benchmarks
./build/bench/benchmarks/cppkit_benchmarks --filter=thread_pool
```

`--filter` 按名称子串过滤。输出包含总操作数、总耗时、单操作纳秒数和吞吐量。

## 基准项

| 名称 | 说明 |
| --- | --- |
| `thread_pool.post_empty/*` | 提交空任务并等待完成的调度吞吐 |
| `thread_pool.cpu_task/4` | 4 worker 下短 CPU 任务的吞吐 |
| `thread_pool.submit_latency/4` | `submit()` + `future::get()` 的端到端延迟 |
| `log.null_sink/1` | 格式化 + 记录构造，不经过 sink 文本格式化 |
| `log.formatted_sink/1` | 包含 `TextSink` 文本格式化的日志路径 |
| `http.parser.post/1` | 带 header 和 JSON body 的 HTTP 请求增量解析 |
| `websocket.encode_64/1` | 64 字节 masked text 帧编码 |
| `websocket.decode_64/1` | 64 字节 masked text 帧解析 |
| `coro.spawn_join/4` | 4 线程 Runtime 上 `spawn` + `join` 空任务 |

## 基线

参考机器：Intel i7-14650HX，WSL2 Ubuntu 26.04，GCC 15.2.0，Release。

```text
thread_pool.post_empty/1        224.63 ns/op     4.45 Mops/s
thread_pool.post_empty/4       1115.88 ns/op     0.90 Mops/s
thread_pool.post_empty/8       2977.38 ns/op     0.34 Mops/s
thread_pool.cpu_task/4          970.80 ns/op     1.03 Mops/s
thread_pool.submit_latency/4    p50=25.2 us  p95=61.1 us  p99=113.4 us
log.null_sink/1                 135.36 ns/op     7.39 Mops/s
log.formatted_sink/1            151.88 ns/op     6.58 Mops/s
http.parser.post/1              468.75 ns/op     2.13 Mops/s
websocket.encode_64/1          2783.95 ns/op     0.36 Mops/s
websocket.decode_64/1            81.70 ns/op    12.24 Mops/s
coro.spawn_join/4              8425.65 ns/op     0.12 Mops/s
```

原始输出见 [baseline-linux-gcc15.txt](baseline-linux-gcc15.txt)。

## 基线结论

- `post_empty` 在 4/8 线程下明显慢于单线程：所有 worker 竞争同一把全局队列锁。
  这是 work stealing 的首要优化目标。
- `submit_latency` 的 p50 约 25 µs，说明唤醒和 future 路径都有优化空间。
- `websocket.encode_64` 约 2.8 µs/帧，远慢于解码。原因是每帧构造
  `std::random_device` 和 `std::mt19937` 生成 mask，应改为线程局部 RNG。
- `coro.spawn_join` 约 8.4 µs/任务，后续需要评估帧分配器和 Runtime 调度开销。
