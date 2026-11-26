# Step 04：传输层抽象与 TCP 建连

## 目标

建立 gloo 传输层的三层对象模型，并实现 TCP 下“两个进程之间如何建立一条连接”：

| 文件 | 对应 gloo | 说明 |
|------|-----------|------|
| `transport/device.h` | `gloo/transport/device.h` | 工厂：创建 Context |
| `transport/context.h/.cc` | `gloo/transport/context.h/.cc` | 一个通信组内所有 Pair 的集合 |
| `transport/pair.h` | `gloo/transport/pair.h` | 与某一个远端 rank 的连接 |
| `transport/tcp/attr.h` | `gloo/transport/tcp/attr.h` | 设备参数（监听的主机名/IP） |
| `transport/tcp/listener.h/.cc` | `gloo/transport/tcp/listener.h/.cc` | 唯一的监听 socket + accept 线程 + 按 seq 分发 |
| `transport/tcp/device.h/.cc` | `gloo/transport/tcp/device.h/.cc` | 主动/被动角色判定、建连 |
| `transport/tcp/context.h/.cc` | `gloo/transport/tcp/context.h/.cc` | 创建 tcp::Pair |
| `transport/tcp/pair.h/.cc` | `gloo/transport/tcp/pair.h/.cc` | 连接状态机（本步只有建连和关闭） |
| `transport/tcp/helpers.h` | `gloo/transport/tcp/helpers.h` | 握手时读写 8 字节整数 |

## 设计

### 1. 对象模型

```
            ┌──────────── tcp::Device ────────────┐
            │  Listener: 127.0.0.1:54321 (1个端口) │
            └───────┬─────────────────────┬───────┘
          createContext(0,4)        createContext(0,2)     ← 一个 Device 可服务多个通信组
                    │
            tcp::Context(rank=0,size=4)
            ├─ pairs_[1] → Pair(seq=0)  127.0.0.1:54321$0
            ├─ pairs_[2] → Pair(seq=1)  127.0.0.1:54321$1
            └─ pairs_[3] → Pair(seq=2)  127.0.0.1:54321$2
```

所有权：`Device` 被 `Context` 以 `shared_ptr` 持有；`Pair` 被 `Context` 以 `unique_ptr` 持有；
`Pair` 用**裸指针**回指 `Context` 和 `Device`——因为父对象一定比子对象活得久（gloo 的注释里专门解释了这一点）。

### 2. 建连协议

建连前，双方都已从 Store 拿到了对方 Pair 的地址（`ip:port$seq`）。问题是：**谁 connect，谁 accept？**

gloo 的规则（`Device::isInitiator`）：比较双方地址，**较大的一方主动**。双方用同一规则，结果必然一主一被：

```
  主动方 (initiator)                                  被动方 (listener)
  Socket::connect(peer 的 ip:port)  ───TCP 三次握手──> Listener 线程 accept()
  writeSequenceNumber(peer.seq)     ───8 字节 seq────> 读出 seq，放入 connected_[seq]
                                                       Pair::connect → waitForConnection(self.seq)
  ─────────────────── 两边各自拿到一个已连接的 socket ───────────────────
  write(my rank) / read(peer rank)  <──── 双向互换 rank 校验（mini-gloo 新增）───>
```

关键点：

- **一个监听端口服务所有 Pair**：被动方不需要为每个 Pair 开端口，靠 seq 区分连接。
- **连接可能先于 Pair 等待到达**：Listener 把连接暂存在 `connected_` 表中，Pair 晚些来取也没问题。
- **为什么用地址比较而不是 rank 比较**：传输层的 Pair 不需要知道 rank 语义；即使同一进程中两个 Context 共用一个 Device 互连（地址 ip:port 相同，只有 seq 不同）规则仍然成立。
- **超时**：被动方 `waitForConnection` 用条件变量 `wait_for`；主动方 `connect` 遇到“连接被拒绝”会重试直到超时；
  握手期间给 socket 设置 `SO_RCVTIMEO`，握手结束再恢复为不超时（之后接收线程需要无限期阻塞读）。

### 3. Listener 的停止

`accept()` 是阻塞调用，析构时要唤醒它。在 Linux 上关闭一个正被其它线程 accept 的 fd 并不能可靠唤醒，
最简单可移植的方法是 **自己连自己一下**：设置 `done_ = true` 后 connect 自己的监听地址，accept 返回后线程看到 `done_` 退出。

### 4. rank 互换校验（与 gloo 的差异）

gloo 在 seq 写入后就认为连接建立完成。mini-gloo 额外让双方互换一次 rank 并校验，能立刻发现路由错误。
代价是主动方也会阻塞到被动方的 `Pair::connect` 被调用——因此所有 rank 必须按**一致的顺序**连接各个 Pair
（例如都按对端 rank 升序），否则可能互相等待。Step 06 的 `connectFullMesh` 正是按 rank 升序连接的。

## 测试

`test/transport_connect_test.cc` 中的 `connectAll` 手工模拟了 Step 06 才实现的全连接流程：

- 两个 rank、四个 rank 全连接；
- 三个 rank **共用一个 Device**：完全依靠 seq 路由连接（rank 互换校验保证路由正确）；
- 被动方等不到连接时抛 `IoException`；
- 主动/被动判定的反对称性。

## 思考题

1. 如果 rank 0 按 1,2,3 的顺序连接，而 rank 1 按 3,2,0 的顺序连接，在 mini-gloo 中会发生什么？在 gloo 中呢？
2. Listener 的 accept 线程在读取 seq 时是阻塞的。如果有一个恶意客户端连上后什么都不发，会有什么后果？gloo 的事件循环如何避免这个问题？
