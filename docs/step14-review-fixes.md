# Step 14：设计评审与修复

## 目标

完成 Step 00–13 后对整个项目做了一次设计评审（架构、模块划分、文档准确性），本步修复评审中发现的问题。
这也是一个很好的学习素材：**并发代码里的 bug 往往测试跑几百次也碰不到，需要靠推理发现。**

| 类别 | 问题 | 修改 |
|------|------|------|
| 🔴 并发 bug | `UnboundBuffer` 析构与 `notify_all` 竞争，可能对已销毁的条件变量调用 `notify_all` | 所有 `handle*` 在持锁时 notify |
| 🟠 可移植性 | macOS 没有 `MSG_NOSIGNAL`，对端关闭后写入会被 SIGPIPE 杀死 | 每个 socket 设置 `SO_NOSIGPIPE` |
| 🟠 超时 | 阻塞式 `connect` 无视超时，对端不可达时卡住 21 秒 ~ 2 分钟 | 非阻塞 connect + `select`/`poll` |
| 🟠 一致性 | 消息头按主机字节序写，而地址按大端 | 消息头也改为大端 |
| 🟡 模块边界 | `tcp::Context` 既管 Pair 又管消息匹配 | 拆出 `tcp::Matcher`，可脱离网络单测 |
| 🟡 接口 | `transport::Pair::recv` 从未被调用 | 删除，接收统一走 Matcher |
| 🟡 重复代码 | allreduce 与 reduce 各有一份 segment 计算 | 抽出 `detail::RingSegments` |
| 🟡 超时 | Pair 构造时复制一份超时，之后 `setTimeout` 对它无效 | Pair 每次从 Context 读取 |
| 🟡 杂项 | Step 00 的 `version.h` 没有实际用途 | 删除；`getDevice/nextSlot` 注明“为对应 gloo API 保留” |
| 📄 文档 | 6 处描述不准确 | 原地勘误（见第 6 节） |

## 1. 析构与 notify 的竞争（最重要）

修改前：

```cpp
void UnboundBuffer::handleRecvCompletion(int rank, bool inflight) {
  {
    std::lock_guard<std::mutex> lock(m_);
    recvCompletions_.push_back(rank);
    if (inflight) inflightRecvs_--;     // (1) 计数归零
  }                                      // (2) 释放锁
  cv_.notify_all();                      // (4) 访问 cv_
}

UnboundBuffer::~UnboundBuffer() {
  ...
  cv_.wait(lock, [&] { return inflightRecvs_ == 0; });   // (3) 看到 0，返回 → 对象被销毁
}
```

接收线程执行完 (2) 后，析构线程可能因为**虚假唤醒**或**另一个 notify**（例如同时完成的 send）醒来，在 (3) 看到计数为 0
并返回，随后成员 `cv_` 被销毁；接收线程再执行 (4) 时访问的就是已释放的内存。

“先解锁再 notify”是一个常见的性能优化（被唤醒的线程不必立即再去抢锁），但前提是**被通知的对象在 notify 时一定还活着**。
这里条件变量的“谓词成立”恰恰允许对象被销毁，所以必须在持锁时 notify：析构函数要重新拿到锁才能从 `wait` 返回，
而锁要等 `handleRecvCompletion` 整个返回后才会释放。

为什么测试发现不了？竞争窗口只有几条指令宽，而且需要恰好在这时发生一次额外唤醒。这类 bug 适合用
ThreadSanitizer（`-fsanitize=thread`，Linux/macOS 下可用）检测，或者靠代码评审推理发现。

## 2. connect 超时

阻塞式 `connect()` 的耗时由操作系统决定：对端主机不存在、防火墙丢弃 SYN 时，Windows 约 21 秒、Linux 可能 2 分钟以上，
完全不受 Context 超时控制。多机部署时把 IP 写错，程序就会“卡住”很久。

新的 `Socket::connect`：

```
切换为非阻塞 → connect() 返回 EINPROGRESS / WSAEWOULDBLOCK
→ select(Windows) / poll(POSIX) 等待可写，最多等到截止时间
→ getsockopt(SO_ERROR) 取得真正的结果 → 切回阻塞模式
```

平台细节：

- Windows 上非阻塞 connect **失败**时，socket 出现在 `select` 的 `exceptfds` 中而不是 `writefds`，所以要同时监听两者；
- POSIX 用 `poll` 而不是 `select`：`select` 无法处理数值 ≥ `FD_SETSIZE`（通常 1024）的 fd；
- “连接被拒绝”仍然在截止时间内重试（对端可能还没开始监听）；`kNoTimeout` 表示不限时。

新测试 `Socket.ConnectHonorsTimeout` 连接一个不可路由的地址，300ms 超时，实测约 311ms 返回。

## 3. SIGPIPE 与字节序

- **SIGPIPE**：向已被对端关闭的 socket 写数据时，POSIX 默认会给进程发 SIGPIPE，默认动作是终止进程。
  Linux 用 `send(..., MSG_NOSIGNAL)` 屏蔽；macOS/BSD 没有这个标志，要给每个 socket 设置 `SO_NOSIGPIPE`。
  新增 `disableSigpipe(fd)`，在创建和 accept socket 时调用（其它平台上是空操作）。
- **字节序**：`Address` 一直按大端序列化，消息头却直接 `memcpy` 一个结构体（主机字节序）。现在消息头改为
  16 字节大端编码（`encodeUint64/decodeUint64`，见 `tcp/helpers.h`），整个线路协议与主机字节序无关。

## 4. 拆出 Matcher

修改前 `tcp::Context` 有两个职责：创建/持有 Pair，以及消息匹配（pending recv、unexpected 消息、连接关闭状态）。现在：

```
tcp::Context ── 创建 / 持有 / 关闭 Pair
   └── Matcher ── recvFromAny / claimPendingRecv / deliverOrQueue / handlePairClosed / cancelPendingRecvs
```

- `Pair` 的接收线程和 `UnboundBuffer` 都通过 `context->matcher()` 访问；
- 匹配逻辑可以**不建立任何连接**就单独测试：`test/matcher_test.cc` 直接调用 `deliverOrQueue` / `handlePairClosed`
  模拟“收到消息 / 连接断开”，确定性地验证 recv-from-any 选最早到达、按发起顺序匹配、部分来源关闭、buffer 销毁后撤销等行为
  （这些在真实网络测试里依赖时序，很难稳定复现）；
- 锁顺序相应变为 `Matcher::mutex_ → UnboundBuffer::m_`。

同时删除了从未被调用的 `transport::Pair::recv`：接收不绑定 Pair（可能是 recv-from-any），本来就应该由 Context 统一匹配，
接口上只保留 `Pair::send` 反而更准确地表达了这一点。

## 5. RingSegments 与超时

- `mini_gloo/ring_segments.h`：`RingSegments::forAllreduce / forReduce` 计算 segment 划分，`offsets(sendSeg, recvSeg)`
  返回本次迭代的偏移和有符号长度，`chunkOffset/chunkLength` 用于 reduce 的 gather 阶段。两种划分方式的差异
  （allreduce 先定 segment 数，reduce 先定 segment 大小）都保留了 gloo 的原始逻辑。
- `Pair` 不再在构造时复制超时，而是每次调用 `context_->getTimeout()`，`Context::setTimeout` 对已有连接立即生效；
  `Listener::waitForConnection` 也支持了 `kNoTimeout`（之前传 0 会立即超时）。

## 6. 文档勘误

| 文档 | 原描述 | 更正 |
|------|--------|------|
| step05 | gloo 也要求消息长度**等于** recv 长度 | gloo 只要求**不超过**（`GLOO_ENFORCE_LE`），mini-gloo 更严格 |
| step13 | 残留文件会让新 rank 读到过期地址 | 更准确地说：自己的 `set` 会立即失败，其它 rank 可能先读到旧地址 |
| step02 | PyTorch 使用 gloo 的 PrefixStore | PyTorch 用的是自己的 `c10d::PrefixStore`，思路相同 |
| step03 | POSIX 用 `MSG_NOSIGNAL` 避免 SIGPIPE | 仅 Linux；macOS 需要 `SO_NOSIGPIPE` |
| step06 | Store 操作量 O(N²) | 读次数 O(N²)，但总字节数 O(N³)，这正是 gloo TCP 版本优化的对象 |
| plan | 集合算法只依赖 Context + UnboundBuffer | 还依赖 Slot 与规约函数 |
| README | “双平台” | 注明目前只在 Windows + MinGW 上验证过 |

文档是**按步骤的快照**：例如 step05 中“锁顺序是 `Context::mutex_ → UnboundBuffer::m_`”在 `git checkout step-05` 时是准确的，
本步的结构变化只记录在这篇文档中；而上表中的事实性错误直接在原文档中修正。

## 测试

- 新增 `test/matcher_test.cc`（6 个用例，不依赖网络时序）；
- `test/socket_test.cc` 新增 `ConnectHonorsTimeout`、`ConnectRetriesUntilListening`；
- 删除 `test/version_test.cc`；
- 全部测试通过，并对传输层和集合算法测试做了循环压力运行。

## 思考题

1. 在第 1 节的场景中，如果把 `UnboundBuffer` 改为由 `shared_ptr` 管理、接收线程持有 `weak_ptr`，能否同样解决问题？代价是什么？
   （提示：看看 gloo 的 `WeakNonOwningPtr`。）
2. 非阻塞 connect 成功后，`select` 返回“可写”。为什么还必须检查 `SO_ERROR`？
3. 拆出 Matcher 之后，你能想到怎样为 gloo 风格的 rendezvous 协议（NOTIFY_SEND_READY / NOTIFY_RECV_READY）实现另一个 Matcher 吗？
