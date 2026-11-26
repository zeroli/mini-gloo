# Step 06：Context 与全连接（connectFullMesh）

## 目标

把前几步的积木拼起来，得到用户真正使用的“通信组”对象：

| 文件 | 对应 gloo | 说明 |
|------|-----------|------|
| `context.h/.cc` | `gloo/context.h/.cc` | 顶层 Context：rank/size、超时、slot 分配、访问 Pair、创建 buffer |
| `rendezvous/context.h/.cc` | `gloo/rendezvous/context.h/.cc` | `connectFullMesh(store, device)` |
| `transport/context.cc` | `gloo/transport/context.cc` | `createAndConnectAllPairs(store)`：真正的 rendezvous 协议 |
| `test/fixture.h` | `gloo/test/base_test.h` | `spawn(size, fn)`：多线程模拟多 rank 的测试夹具 |

## 设计

### 1. 两个 Context 的分工

```
mini_gloo::Context                 （用户/算法看到的通信组）
  ├─ rank, size, timeout
  ├─ device_            ──> transport::Device         （监听端口）
  └─ transportContext_  ──> transport::Context        （传输细节）
                               ├─ pairs_[i]           （与各 rank 的连接）
                               └─ 消息匹配状态          （Step 05）
```

顶层 Context 不依赖任何具体传输；集合算法只通过 `getPair()`、`createUnboundBuffer()`、`getTimeout()` 与它交互。
`rendezvous::Context` 是“用 Store 建连”的子类——gloo 中还有基于 MPI 的 `mpi::Context`，它用 MPI 交换地址，这就是把建连方式做成子类的原因。

### 2. rendezvous 协议（`createAndConnectAllPairs`）

以 size=3 为例，key 是 rank 号，value 是该 rank 为其它每个 rank 创建的 Pair 地址拼接（按对端 rank 升序，跳过自己）：

```
rank 0:  set("0", [addr(0→1) | addr(0→2)])
rank 1:  set("1", [addr(1→0) | addr(1→2)])
rank 2:  set("2", [addr(2→0) | addr(2→1)])

rank 1 连接 rank 0：wait("0") → get("0") → 取第 index 个地址
         index = (1 > 0) ? 1-1 : 1 = 0   → addr(0→1)  ✓
rank 1 连接 rank 2：wait("2") → get("2") → index = (1 > 2) ? 0 : 1 = 1 → addr(2→1) ✓
```

`extractAddress` 中的下标调整（`rank > i ? rank - 1 : rank`）是因为 rank i 的列表里没有它自己。
所有地址必须等长（TCP 地址固定 14 字节），这样才能用 `总长度 / (size-1)` 切分。

每个 rank 只写 **1 个 key**、读 **size-1 个 key**：Store 操作次数是写 O(N)、读 O(N²)。
但每个 value 含有 N-1 个地址，所以 Store 传输的**总字节数是 O(N³)**——这正是 gloo 的 TCP 传输重写
`createAndConnectAllPairs` 要优化的（每个 rank 只发布一次设备地址 + 一组 seq，总字节数降到 O(N²)，见下文）。

### 3. 连接顺序

每个 rank 都按对端 rank 升序连接。由于 Step 04 中的 rank 互换握手是双向阻塞的，统一的顺序保证了不会循环等待：
把每个连接看成无序对 (min, max)，每个 rank 处理连接的顺序都与 (min, max) 的字典序一致。

### 4. 超时

- `Context::setTimeout` 默认 30s，会传给 transport::Context，再传给每个 Pair（建连超时）和每个 UnboundBuffer（默认等待超时）。
- `store->wait(key, timeout)` 在某个 rank 没有出现时抛 `IoException`（测试 `MissingRankTimesOut`）。

### 5. 测试夹具

```cpp
test::spawn(4, [](std::shared_ptr<Context> ctx) {
  // 在 4 个线程中执行，每个线程是一个 rank，已经建好全连接
});
```

每个 rank 有自己的 Device（独立监听端口），共享一个 HashStore。`fn` 返回后各线程**各自**销毁 Context，
与多进程场景一致（优雅关闭要求对端也关闭，见 Step 05）。后续所有集合算法的测试都基于它。

## 与 gloo 的差异

- 在 Windows 上测试 `FileStoreRendezvous` 时偶发 “File cannot be opened”：文件已经 rename 到位，
  但刚创建的文件可能被杀毒软件等短暂独占打开。因此 `FileStore::get` 打开失败、`set` 中 rename 失败时会短暂重试
  （gloo 主要运行在 Linux 上，没有这个处理）。这也说明了分布式系统中“多实例并行测试”的价值。
- gloo 的 `createAndConnectAllPairs` 还会把主机名写进 Store 来计算“本机 rank（local rank）”，用于共享内存等优化，这里省略；
  gloo 的 TCP 传输还重写了该函数，所有 Pair 共享 Device 的地址，只发布一次地址和一组 seq 以减小 Store 数据量。
- 省略 `ContextFactory`（用一个已连接的 Context 快速创建新 Context）、`closeConnections()` 和 `base` 参数。

## 测试

`test/context_test.cc`：参数校验、`nextSlot`、size ∈ {1,2,3,5,8} 的全连接与环形 ping、
每个 rank 独立 FileStore 实例共享目录（与多进程等价）、PrefixStore 在同一 Store 上先后建立两个组、缺席 rank 导致超时。

## 思考题

1. 如果每个 rank 为每个对端单独写一个 key（如 `"0/1"`），和把 N-1 个地址拼在一个 key 里相比，各有什么优缺点？
2. FileStore 场景下，如果上一次运行留下的文件没有清理，再次运行会发生什么？PyTorch 是怎么避免的？
