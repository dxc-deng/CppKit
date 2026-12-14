# CppKit 基准测试

基准测试使用自定义轻量 harness，不引入第三方基准库。默认不构建，避免影响正常
编译和 CI。吞吐类基准会预热后运行 3 次并取最优值，以降低 WSL/调度噪声。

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
| `thread_pool.cpu_task/*` | 短 CPU 任务在不同 worker 数下的吞吐 |
| `thread_pool.mixed/4` | 长任务与短任务混合，用于观察 work stealing |
| `thread_pool.submit_latency/4` | `submit()` + `future::get()` 的端到端延迟 |
| `log.null_sink/1` | 格式化 + 记录构造，不经过 sink 文本格式化 |
| `log.formatted_sink/1` | 包含 `TextSink` 文本格式化的日志路径 |
| `http.parser.post/1` | 带 header 和 JSON body 的 HTTP 请求增量解析 |
| `websocket.encode_64/1` | 64 字节 masked text 帧编码 |
| `websocket.decode_64/1` | 64 字节 masked text 帧解析 |
| `net.tcp_echo_64/1` | 本机 TCP echo 单次往返延迟 |
| `net.tcp_echo_batch_64/1` | 64 条消息流水线发送后的单条吞吐 |
| `coro.spawn_join/4` | 4 线程 Runtime 上 `spawn` + `join` 空任务 |
| `container.small_vector_push8` | 8 个 int 内联 `SmallVector` push |
| `container.vector_push8` | 同规模 `std::vector` 对照 |
| `container.ring_buffer_push_pop16` | 固定容量 RingBuffer push/pop |
| `container.small_flat_map_lookup16` | 16 项 SmallFlatMap 查找 |
| `container.slot_map_insert_erase16` | SlotMap 插入/删除 |
| `container.lru_put_get16` | LruCache put/get |
| `container.segmented_vector_push16` | SegmentedVector 追加 |
| `container.spsc_push_pop16` | SpscQueue 单线程 push/pop |
| `container.dynamic_bitset_set128` | DynamicBitset 128 位写入 |

## 测试环境

- Intel Core i7-14650HX
- WSL2 Ubuntu 26.04
- GCC 15.2.0，Release
- 内核和 WSL 调度会带来明显波动，下表的绝对值只作为同机参考

## 优化前后

原始输出：

- [baseline-linux-gcc15.txt](baseline-linux-gcc15.txt)
- [after-work-stealing-linux-gcc15.txt](after-work-stealing-linux-gcc15.txt)

| 基准 | 优化前 | 优化后 | 变化 |
| --- | ---: | ---: | ---: |
| `thread_pool.post_empty/1` | 224.63 ns | 254.18 ns | -13% |
| `thread_pool.post_empty/4` | 1115.88 ns | 613.84 ns | +82% |
| `thread_pool.post_empty/8` | 2977.38 ns | 865.16 ns | +244% |
| `thread_pool.cpu_task/4` | 970.80 ns | 416.22 ns | +133% |
| `thread_pool.submit_latency/4` p50 | 25.2 µs | 21.7 µs | +16% |
| `log.null_sink/1` | 135.36 ns | 125.51 ns | +8% |
| `log.formatted_sink/1` | 151.88 ns | 151.74 ns | 0% |
| `http.parser.post/1` | 468.75 ns | 449.88 ns | +4% |
| `websocket.encode_64/1` | 2783.95 ns | 57.85 ns | +48 倍 |
| `websocket.decode_64/1` | 81.70 ns | 79.76 ns | +2% |
| `coro.spawn_join/4` | 8425.65 ns | 3539.43 ns | +138% |

优化后新增基准：

| 基准 | 结果 |
| --- | ---: |
| `thread_pool.cpu_task/1` | 1139.47 ns/op |
| `thread_pool.cpu_task/8` | 659.90 ns/op |
| `thread_pool.mixed/4` | 611.67 ns/op |
| `net.tcp_echo_64/1` | p50 50.6 µs，p95 172.1 µs |
| `net.tcp_echo_batch_64/1` | 1962.21 ns/消息 |

## 结论

- 全局队列锁竞争是原 ThreadPool 的主要瓶颈。改为每 worker 本地高/普通/低优先级
  队列 + 空闲窃取后，4/8 线程空任务吞吐分别提升约 1.9 倍和 3.4 倍，4 线程短
  CPU 任务提升约 2.4 倍。
- 单线程空任务路径退化约 13%，原因是每任务原子计数、每 worker 队列和空闲自旋；
  对真实任务这笔开销会被计算/IO 摊薄。后续可继续压缩单线程快路径。
- `websocket.encode_64` 原来每帧构造 `random_device` 和 `mt19937`，改为线程局部
  RNG 后从 2.8 µs 降到约 60 ns。
- `coro.spawn_join` 提升约 2.4 倍，主要来自底层 ThreadPool 调度改善。
- 下一阶段性能目标：TCP 往返延迟、日志异步路径、`submit` p99、单线程热路径。
