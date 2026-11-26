# Step 03：Socket 与 TCP 地址

## 目标

为 TCP 传输层准备两块基石：

| 文件 | 对应 gloo | 说明 |
|------|-----------|------|
| `transport/address.h` | `gloo/transport/address.h` | 地址抽象：`bytes()` 序列化、`str()` 打印 |
| `transport/tcp/net.h/.cc` | `gloo/common/win.h` 等 | Winsock / POSIX 差异集中处理 |
| `transport/tcp/address.h/.cc` | `gloo/transport/tcp/address.h/.cc` | IPv4 + 端口 + **序列号** |
| `transport/tcp/socket.h/.cc` | `gloo/transport/tcp/socket.h/.cc` | socket 句柄 RAII 封装、阻塞读写 |

## 设计

### 1. 为什么地址里有“序列号”？

gloo 的 TCP 传输中，**一个 Device 只开一个监听端口**，而一个进程会和 N-1 个对端各建一个 `Pair`。
当对端连进来时，监听方需要知道这条连接属于哪个 Pair。gloo 的做法是：

```
每个 Pair 的地址 = Device 的监听 IP:端口 + 该 Pair 独有的 seq
主动方连上监听端口后，第一件事是把“对端 Pair 的 seq”写过去
被动方的 Listener 读到 seq，就把这条连接交给对应的 Pair
```

所以地址的格式是 `127.0.0.1:54321$3`，`$3` 就是 seq。`seq == -1` 表示 Device 监听地址本身。
这一机制在 Step 04 中具体实现。

### 2. 地址序列化

地址需要放进 Store 和其它进程交换，必须有确定的二进制格式。gloo 直接 memcpy 一个包含
`sockaddr_storage` 的平凡可拷贝结构体；我们逐字段编码成固定 14 字节，避免结构体填充、平台差异：

```
[0,4)  IPv4（网络字节序）  [4,6) 端口（大端）  [6,14) seq（大端 int64）
```

### 3. 跨平台 socket

主要差异集中在 `net.h/.cc`：

| 差异 | Windows | POSIX |
|------|---------|-------|
| 句柄类型 | `SOCKET`（无符号） | `int` |
| 初始化 | 需要 `WSAStartup`（`std::call_once` 保证一次） | 无 |
| 错误码 | `WSAGetLastError()` | `errno` |
| 关闭 | `closesocket` | `close` |
| SIGPIPE | 无此信号 | Linux：`send(..., MSG_NOSIGNAL)`；macOS/BSD 没有 `MSG_NOSIGNAL`，需要 `setsockopt(SO_NOSIGPIPE)`（Step 14 补上） |

### 4. Socket 类的阻塞 IO 语义

- `writeAll`：循环 `send` 直到写完；处理 `EINTR` 和“部分写入”。
- `readAll`：循环 `recv` 直到读满。区分两种 EOF：
  - 一个字节都没读到就 EOF → 返回 `false`（对端正常关闭，消息边界处结束）；
  - 读到一半 EOF → 抛 `IoException`（消息被截断，协议错误）。
  这个区分让上层接收线程可以优雅地处理对端关闭（Step 05）。
- `connect`：如果对端还没 `listen`（ECONNREFUSED），在超时时间内重试。
- `shutdownWrite`（半关闭）/`shutdownBoth`：后者可以唤醒其它线程中阻塞的 `recv`，用于关闭接收线程。
- 只支持移动、不支持拷贝，确保一个句柄只被 close 一次。

### 5. 与 gloo 的差异：阻塞 IO + 线程 vs 非阻塞 IO + 事件循环

gloo 的 TCP 传输使用 **非阻塞 socket + epoll 事件循环**（`tcp/loop.cc`）：一个后台线程处理该 Device 上所有连接的读写事件，
`Pair::handleEvents` 是一个状态机，需要处理“读了一半”“写了一半”等中间状态。

mini-gloo 采用 **阻塞 socket + 每个 Pair 一个接收线程**：

| | gloo（epoll） | mini-gloo（线程） |
|---|---|---|
| 线程数 | 每个 Device 1 个 | 每个 Pair 1 个（N-1 个） |
| 读写代码 | 状态机，要保存部分读写进度 | 直线式 `readAll/writeAll` |
| 可扩展性 | 好（上千连接） | 一般（几十个 rank 没问题） |
| 跨平台 | 需要 libuv 才能支持 Windows | 天然跨平台 |

对于学习目的，阻塞模型可以让我们把注意力放在 **协议和算法** 上，而不是 IO 多路复用的细节。

## 测试

`test/socket_test.cc`：地址序列化往返、未设置 seq、非法输入、主机名解析；
4MB 回环传输（验证循环读写）、EOF 语义（整体 EOF 返回 false、半包 EOF 抛异常）、`getsockname/getpeername`。

## 思考题

1. 为什么 `readAll` 要区分“开头 EOF”和“中途 EOF”？如果都返回 false，上层会出什么问题？
2. 如果去掉 `MSG_NOSIGNAL`，在 Linux 上对一个已关闭的连接写数据会发生什么？
