# Step 05：数据通路 —— UnboundBuffer 的 send / recv

## 目标

这是整个传输层最核心的一步：让两个 rank 之间真正地收发数据，并提供集合算法需要的全部语义。

| 文件 | 对应 gloo | 说明 |
|------|-----------|------|
| `transport/unbound_buffer.h` | `gloo/transport/unbound_buffer.h` | 接口：send/recv/recv-from-any/waitSend/waitRecv/abort |
| `transport/pair.h`、`transport/context.h` | 同名文件 | 增加 `Pair::send/recv`、`Context::createUnboundBuffer` |
| `transport/tcp/unbound_buffer.h/.cc` | `gloo/transport/tcp/unbound_buffer.*` | 完成事件计数、超时、错误传播 |
| `transport/tcp/context.h/.cc` | `gloo/transport/tcp/context.*`、`transport/context.cc` | **消息匹配中心**：pending recv 与 unexpected 消息 |
| `transport/tcp/pair.h/.cc` | `gloo/transport/tcp/pair.*` | 线路格式、发送、接收线程、两阶段优雅关闭 |

## 1. UnboundBuffer 的语义

```cpp
std::vector<float> data(n);
auto buf = context->createUnboundBuffer(data.data(), n * sizeof(float));
buf->send(/*dst*/1, /*slot*/7);                 // 发起，立即返回
buf->recv(/*src*/2, /*slot*/7, offset, nbytes); // 发起，立即返回
buf->recv({1, 2, 3}, /*slot*/9);                // recv-from-any：任意一个先到的
buf->waitSend();                                // 等待一个 send 完成
int src; buf->waitRecv(&src, timeout);          // 等待一个 recv 完成，得到来源 rank
```

- **异步**：`send/recv` 只是发起，`waitSend/waitRecv` 等待完成。一个 buffer 上可以同时挂多个操作，
  每次 `wait` 消费一个“完成事件”（内部是 `deque<int>`，存的是对端 rank）。
- **slot（标签）**：消息靠 `(来源 rank, slot)` 匹配。同一 `(rank, slot)` 上的多条消息按 FIFO 顺序匹配。
  集合算法会给每种操作、每个 tag 分配不同的 slot（Step 07），使并发的多个集合操作互不干扰。
- **Unbound**：buffer 不绑定 Pair，可以发给/收自任意 rank——这是 gloo 新 API 相对老 `Buffer` 的最大改进。
- **超时**：`kUnsetTimeout(-1)` 表示用 Context 默认超时，`kNoTimeout(0)` 表示永久等待；超时抛 `IoException`。
- **abort**：`abortWaitRecv()` 让正在 `waitRecv` 的线程返回 `false`（PyTorch 用它来取消操作）。

## 2. 线路格式

```
+----------------+----------------+-------------------+
| slot  (u64)    | nbytes (u64)   | payload (nbytes)  |
+----------------+----------------+-------------------+
```

不超过 4KB 的消息把头和负载拼进一个栈上缓冲区，只调用一次 `send()`，避免小包被拆成两个 TCP 段。

## 3. 发送路径

```
UnboundBuffer::send → 参数检查 → Pair::send
  lock(writeMutex_) → writeAll(header + payload) → unlock
  buf->handleSendCompletion(rank)
```

发送在**调用者线程中同步完成**：`writeAll` 返回意味着数据已全部拷进内核发送缓冲区，用户内存可以复用了，
因此此时就可以把 send 标记为完成。`writeMutex_` 保证多个线程同时向同一对端发送时，消息不会交错。

**为什么同步发送不会死锁？** 考虑 4 个 rank 同时向右邻居发送 8MB（测试 `RingExchangeLargeMessages`）：
如果没有人读 socket，发送缓冲区写满后 `send` 就会阻塞，所有 rank 都卡在 send 上。
但在我们的设计里，**每个 Pair 都有一个接收线程持续读取 socket**，与用户线程是否调用 recv 无关，所以发送总能前进。

## 4. 接收路径与消息匹配

接收线程（`Pair::recvLoop`）不断读取消息，交给 `tcp::Context` 匹配。Context 维护两张表（受同一把锁保护）：

```
pendingRecvs_[slot]      : deque<PendingRecv{buf, ranks, offset, nbytes}>   已发起、未收到
unexpected_[rank][slot]  : deque<{arrival, vector<char>}>                   已收到、未发起
```

```
接收线程读到消息头 (slot, nbytes)
   │
   ├─ claimPendingRecv(rank, slot) 找到匹配的 pending recv？
   │     是 → 【快速路径】登记 inflight，把负载直接 read 进用户 buffer（零拷贝）→ 完成
   │     否 → 【慢速路径】把负载 read 进临时 vector
   │            └─ deliverOrQueue：再查一次 pending recv（读负载期间用户可能刚发起 recv）
   │                  有 → memcpy 到用户 buffer → 完成
   │                  无 → 放入 unexpected_[rank][slot]
   │
用户线程调用 recv(ranks, slot)
   └─ recvFromAny：在 ranks 的 unexpected 队列里找最早到达的一条
         有 → memcpy → 完成
         无 → 放入 pendingRecvs_[slot]
```

几个关键的并发细节：

1. **为什么慢速路径要“再查一次”？** 接收线程读负载时没有持锁（不能持锁做 IO）。如果用户恰好在这期间发起了 recv，
   它在 unexpected 表里找不到消息（还没放进去），于是登记成 pending；如果接收线程读完负载后直接入队 unexpected，
   这两者就永远错过了。持锁“再查一次 pending”消除了这个竞态。
2. **inflight 计数**：快速路径在锁外把数据写进用户 buffer。如果此时 buffer 被析构（例如用户等待超时后放弃了），
   就会写入已释放的内存。所以认领时 `beginInflightRecv()`，buffer 析构时先从 Context 撤销所有 pending recv，
   再等待 inflight 归零。
3. **recv-from-any 的公平性**：unexpected 消息带全局到达序号，从多个候选 rank 中选择最早到达的。
4. **锁顺序**：`Context::mutex_ → UnboundBuffer::m_`，UnboundBuffer 持有自己的锁时从不调用 Context，避免死锁。
5. **大小不匹配**：mini-gloo 要求 recv 期望的字节数**等于**消息长度，否则该 recv 以 `IoException` 失败，负载被丢弃以保持字节流同步。
   gloo 的要求宽松一些：消息长度**不超过** recv 的长度即可（`tcp/pair.cc` 中的 `GLOO_ENFORCE_LE(op.preamble.length, op.nbytes)`），
   超过时在事件循环中抛出 “Received data size doesn't match expected size” 并使该 Pair 进入错误状态。
   mini-gloo 选择更严格的相等检查，是为了尽早暴露“各 rank 调用的集合操作不一致”这类 bug。

## 5. 错误传播与优雅关闭

- 接收线程读到 EOF 或出错 → `Context::handlePairClosed(rank)`：标记该 rank 已关闭，
  并让**所有来源都已关闭**的 pending recv 立即失败。因此一个进程崩溃/退出时，其它进程会很快得到 `IoException`，而不是等到超时。
- 关闭分两阶段（`tcp::Context` 析构）：
  1. 对**所有** Pair `closeWrite()`：`shutdown(SHUT_WR)` 发送 FIN；
  2. 对每个 Pair `close()`：等待接收线程读到对端的 FIN 后退出，再 `close` socket。

  为什么要等对端的 FIN？如果直接 close 一个接收缓冲区里还有数据的 socket，TCP 会发送 RST 而不是 FIN，
  而 RST 可能导致**我们刚刚发出、对端还没来得及读的数据被丢弃**。为什么要两阶段？如果每个 Pair 都“发 FIN 然后等 FIN”，
  不同 rank 关闭 Pair 的顺序不同就可能循环等待。对端长时间不关闭时，超时后强制 `shutdown(SHUT_RDWR)`。

## 6. 与 gloo 的差异：eager 协议 vs rendezvous 协议

gloo 的 TCP Pair 有四种操作码：

| opcode | 含义 |
|--------|------|
| `NOTIFY_SEND_READY` | 发送方：“我有一条 slot=X 的消息要发给你” |
| `NOTIFY_RECV_READY` | 接收方：“我已经为 slot=X 准备好了 buffer” |
| `SEND_UNBOUND_BUFFER` | 真正的数据 |

gloo 中 **只有当发送方收到 `NOTIFY_RECV_READY` 后才发送数据**（`handleRemotePendingRecv`），
接收方因此总能把数据直接写进用户 buffer，**从不需要缓存**；代价是每条消息多一次控制消息往返，
并且需要 `Tally / Mutator / expectedNotifications_` 等复杂的簿记（见 `gloo/transport/context.h`）。

mini-gloo 采用 **eager 协议**：发送方直接发数据，接收方没准备好就先缓存（unexpected 队列）。

| | gloo（rendezvous） | mini-gloo（eager） |
|---|---|---|
| 内存拷贝 | 永远零拷贝 | recv 先发起时零拷贝，否则多一次 memcpy |
| 延迟 | 多一次控制消息往返 | 无额外往返 |
| 接收端内存 | 有界 | 无界（发送方跑得太快时会堆积） |
| 实现复杂度 | 高 | 低 |

MPI 实现通常两者兼用：小消息 eager、大消息 rendezvous。

## 测试

`test/transport_data_test.cc`：recv 先发起 / send 先发生两条路径、slot 独立、同 slot FIFO、recv-from-any、
0 字节消息、4 rank 环形同时收发 8MB、超时、abort、大小不匹配、对端关闭使 pending recv 立即失败、非法参数。
`test/transport_util.h` 提供 `runRanks`（多线程模拟多 rank）和 `connectAll`（手工全连接，并在析构时并行关闭）。

## 思考题

1. 如果去掉每个 Pair 的接收线程，改为在 `waitRecv` 中由用户线程读 socket，同步发送还能保证不死锁吗？
2. eager 协议下，一个 rank 连续向另一个从不调用 recv 的 rank 发送数据会发生什么？gloo 的协议下呢？
3. 为什么 `handlePairClosed` 只让“所有来源都已关闭”的 recv 失败，而不是“任一来源关闭”？
