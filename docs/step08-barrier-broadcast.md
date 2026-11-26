# Step 08：Barrier 与 Broadcast

## 目标

实现前两个集合操作，并确立所有集合操作共同的 **Options + 函数** API 风格：

| 文件 | 对应 gloo | 算法 |
|------|-----------|------|
| `barrier.h/.cc` | `gloo/barrier.h/.cc` | 传播屏障（dissemination barrier），⌈log₂N⌉ 轮 |
| `broadcast.h/.cc` | `gloo/broadcast.h/.cc` | 二项树广播（binomial tree），⌈log₂N⌉ 轮 |

## 1. Options + 函数 风格的 API

```cpp
BroadcastOptions opts(context);
opts.setRoot(0);
opts.setOutput(data.data(), n);    // 模板：记录元素大小 sizeof(T)，并创建 UnboundBuffer
opts.setTag(3);                    // 可选：并发操作时区分
opts.setTimeout(5s);               // 可选：默认取 context->getTimeout()
broadcast(opts);
```

这是 gloo 新式 API 的统一模式：

- **Options 对象持有一切参数**，包括由 `context->createUnboundBuffer` 创建的 buffer；集合函数本身无状态。
- `setInput/setOutput` 是模板，在这里一次性把类型信息变成 `elementSize`，之后算法只处理字节。
- 集合函数是 Options 的 `friend`，可以直接读取 protected 成员，而用户只能通过 setter 修改。
- Options 可以重复使用：同一个 opts 多次调用 `broadcast(opts)`，省去重复创建 buffer 的开销。

## 2. Barrier：传播屏障

```
for (d = 1; d < N; d *= 2):
    recv from (rank - d) mod N
    send to   (rank + d) mod N
    wait both
```

正确性直觉：把“rank r 已到达”看作一条信息。第 k 轮后，知道 r 已到达的 rank 集合是 `{r, r+1, ..., r+2^k-1}`，
集合大小每轮翻倍，⌈log₂N⌉ 轮后覆盖所有 rank。由于每个 rank 都要收到上一轮的消息才能进入下一轮，
任何 rank 离开屏障时，所有 rank 的“已到达”信息都已经传到它这里了。

```
N=5, 观察 rank 0 的信息传播：
  d=1: 0 → 1                      知道者 {0,1}
  d=2: 0 → 2, 1 → 3               知道者 {0,1,2,3}
  d=4: 0 → 4, ...                 知道者 {0,1,2,3,4}
```

细节：

- buffer 大小为 0（`createUnboundBuffer(nullptr, 0)`），只需要“消息到达”这个事件。
- 所有轮次使用**同一个 slot**。不会串轮，因为第 k 轮的发送方是 `rank - 2^k`，各轮来源 rank 互不相同；
  连续两次 barrier 使用相同 tag 也安全，因为同一 `(rank, slot)` 上的消息严格 FIFO。
- 与“所有人发给 rank 0、rank 0 再通知所有人”的中心化屏障相比，没有单点瓶颈，轮数为 O(log N)。

## 3. Broadcast：二项树

先把 rank 映射为“虚拟 rank”：`vrank = (rank - root) mod N`，使 root 的 vrank 为 0。第 i 轮，所有 `vrank < 2^i` 的进程
（已经持有数据）把数据发给 `vrank + 2^i`：

```
N=8, root=0
  i=0:  0→1
  i=1:  0→2  1→3
  i=2:  0→4  1→5  2→6  3→7
```

代码中的 mask 技巧：mask 初始为 `2^dim - 1`（全 1），第 i 轮清掉第 i 位，`(vrank & mask) == 0` 等价于 `vrank < 2^(i+1)`，
即本轮的参与者；其中第 i 位为 0 的是发送方，为 1 的是接收方，对端是 `vrank ^ (1<<i)`。

细节：

- **recv 必须同步等待**（拿到数据才能转发），**send 可以异步**：最后统一 `waitSend`。
- 非 root 不能设置 input；非 root 在 output 上接收后，再用 output 作为下一轮的发送源（代码中 `in = out`）。
- root 设置了独立的 input 时，最后把 input 拷贝到自己的 output。
- 总通信量：每个非 root 进程恰好接收一次；延迟 ⌈log₂N⌉ 轮。对于很大的消息，带宽最优的做法是
  “scatter + allgather”（每个进程只收发约 2× 数据量），gloo 没有实现，这里也不实现。

## 与 gloo 的差异

与 gloo 新式实现逐行对应，无算法上的差异。gloo 还保留了老式算法类（`BarrierAllToAll`、`BarrierAllToOne`、
`BroadcastOneToAll` 等），这里不实现。

## 测试

`test/barrier_broadcast_test.cc`：

- 屏障：size ∈ {1,2,3,4,7}，随机延迟到达，检查“通过屏障时所有 rank 都已到达”；缺席 rank 导致超时；
- 广播：size ∈ {1,2,3,5,8} × 所有 root、root 独立 input、16MB 大数据、
  **同一 rank 上两个线程用不同 tag 并发广播**、非法参数。

## 思考题

1. 传播屏障中如果把 `recv` 放在 `send` 之后，会有问题吗？在 gloo 的 rendezvous 协议下呢？
2. 二项树广播中，root 发送了多少次？叶子节点呢？如果改成“root 依次发给所有人”，延迟和 root 的负载如何变化？
