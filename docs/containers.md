# CppKit 容器扩充

容器模块位于 `include/cppkit/container/`，命名空间 `cppkit::container`。
目标不是重写 `vector` / `map`，而是补足标准库没有覆盖或不够可控的场景：

- 小对象避免堆分配
- 固定容量零分配
- 节点零分配
- 稳定句柄
- 缓存友好的小 map
- 单生产者/单消费者无锁队列
- 多生产者/多消费者同步队列
- 分块存储与动态位集

## 容器列表

| 容器 | 头文件 | 特点 |
| --- | --- | --- |
| `SmallVector<T, N>` | `SmallVector.h` | 内联 `N` 个元素，超过后切换堆 |
| `RingBuffer<T>` | `RingBuffer.h` | 固定容量 FIFO，构造后零分配 |
| `IntrusiveList<T>` | `IntrusiveList.h` | 节点零分配，O(1) erase |
| `SlotMap<T>` | `SlotMap.h` | 稳定 `SlotKey` + generation 校验 |
| `SmallFlatMap<K, V, N>` | `SmallFlatMap.h` | 排序连续存储的小 map |
| `SmallFlatSet<K, N>` | `SmallFlatMap.h` | 排序连续存储的小 set |
| `SpscQueue<T>` | `SpscQueue.h` | 单生产者/单消费者无锁有界队列 |
| `MpmcQueue<T>` | `MpmcQueue.h` | 多生产者/多消费者有界阻塞队列 |
| `LruCache<K, V>` | `LruCache.h` | O(1) 淘汰，内部使用 IntrusiveList |
| `SegmentedVector<T>` | `SegmentedVector.h` | 分块存储，元素地址稳定 |
| `DynamicBitset` | `DynamicBitset.h` | 64 位 word 存储，替代 `vector<bool>` |

## 使用示例

```cpp
#include <cppkit/container/SmallVector.h>
#include <cppkit/container/RingBuffer.h>
#include <cppkit/container/SlotMap.h>

cppkit::container::SmallVector<int, 8> ids;
ids.push_back(1);

cppkit::container::RingBuffer<int> recent(16);
recent.push_overwrite(42);

cppkit::container::SlotMap<int> objects;
auto key = objects.insert(7);
if (int* value = objects.try_get(key)) {
  *value = 8;
}
objects.erase(key);  // key 失效，后续复用槽位 generation 增加
```

## 内部接入

容器已经用于现有模块，而不是只作为独立组件存在：

- `HttpHeaders` 使用 `SmallVector<pair<string, string>, 4>`，常见 header 数量不触发
  堆分配；`entries()` 返回只读 `std::span`。
- `AsyncSink` 使用 `RingBuffer<LogRecord>`，队列容量固定，溢出策略保持不变。
- `LruCache` 使用 `IntrusiveList` 维护访问顺序，`unordered_map` 负责查找。

## 语义与约束

- 所有容器默认使用 `std::allocator`，暂未暴露自定义 allocator 模板参数。
- `RingBuffer`、`IntrusiveList`、`SlotMap`、`LruCache` 本身不是线程安全的。
- `SpscQueue` 严格要求一个生产者线程和一个消费者线程。
- `MpmcQueue` 使用 mutex + condition_variable，先保证正确性和可关闭语义。
- `IntrusiveList` 的元素必须公开继承 `IntrusiveListNode`；节点析构前必须从链表
  移除或先 `clear()`。
- `SegmentedVector` 的引用/指针在 append、pop、clear 之外保持稳定。
- `SlotMap` 的 key 在 erase/clear 后失效；槽位复用不会让旧 key 命中新对象。

## 测试

`tests/container/` 覆盖：

- 内联/堆切换、insert/erase/resize、move-only
- 环形环绕、覆盖策略、连续可读区
- 侵入式链表遍历删除、移动节点
- SlotMap generation、迭代跳过空洞、clear 失效
- SmallFlatMap 排序、扩容、move-only value
- SPSC 环绕、单线程 FIFO、跨线程压力
- MPMC 溢出、阻塞唤醒、close、多生产者/多消费者压力
- LRU 访问顺序、淘汰、move-only value
- SegmentedVector 地址稳定性、非默认构造类型
- DynamicBitset resize/count/all/flip/words

容器测试目标：`cppkit_container_tests`。

## 基准

本机 Release 示例（同机相对值，不代表其他平台）：

| 基准 | 结果 |
| --- | --- |
| `container.small_vector_push8` | ~0.54 ns/op |
| `container.vector_push8` | ~1.27 ns/op |
| `container.ring_buffer_push_pop16` | ~5.68 ns/op |
| `container.small_flat_map_lookup16` | ~2.81 ns/op |
| `container.slot_map_insert_erase16` | ~2.76 ns/op |
| `container.lru_put_get16` | ~6.18 ns/op |
| `container.segmented_vector_push16` | ~2.12 ns/op |
| `container.spsc_push_pop16` | ~1.08 ns/op |
| `container.dynamic_bitset_set128` | ~0.98 ns/op |

运行：

```bash
cmake --preset bench
cmake --build --preset bench -j
./build/bench/benchmarks/cppkit_benchmarks --filter=container.
```
