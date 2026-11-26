# mini-gloo 总体计划

## 1. gloo 是什么

gloo 是 Facebook（现 PyTorch）开源的集合通信库，PyTorch `torch.distributed` 的 CPU 后端就是它。
它提供 allreduce、broadcast、barrier、allgather 等集合通信原语，底层通过 TCP / ibverbs / libuv 传输数据。

## 2. gloo 的分层结构

阅读 gloo 源码后，可以把它划分为以下几层（自底向上）：

```
┌──────────────────────────────────────────────────────────────┐
│ 集合算法  gloo/allreduce.cc broadcast.cc barrier.cc ...       │  ← 只依赖 Context、UnboundBuffer、Slot、规约函数
├──────────────────────────────────────────────────────────────┤
│ 公共工具  gloo/types.h (Slot)  gloo/math.h (规约函数)          │
├──────────────────────────────────────────────────────────────┤
│ 上下文    gloo/context.h  gloo/rendezvous/context.h           │  ← rank/size/timeout，持有传输上下文
├──────────────────────────────────────────────────────────────┤
│ 传输抽象  gloo/transport/{device,context,pair,unbound_buffer} │  ← 纯虚接口
│ TCP 实现  gloo/transport/tcp/*                                │  ← Listener、Pair、收发协议
├──────────────────────────────────────────────────────────────┤
│ 集合点    gloo/rendezvous/{store,hash_store,file_store,...}   │  ← 进程间交换地址的 KV 存储
├──────────────────────────────────────────────────────────────┤
│ 基础设施  gloo/common/{error,logging,string}.h                 │
└──────────────────────────────────────────────────────────────┘
```

一个 gloo 程序的典型流程：

```cpp
auto dev   = gloo::transport::tcp::CreateDevice(attr);           // 1. 创建传输设备（监听端口）
auto store = gloo::rendezvous::FileStore("/tmp/rdzv");           // 2. 共享 KV 存储
auto ctx   = std::make_shared<gloo::rendezvous::Context>(rank, size);
ctx->connectFullMesh(store, dev);                                // 3. 通过 store 交换地址，两两建连
gloo::AllreduceOptions opts(ctx);                                // 4. 执行集合通信
opts.setOutput(data, count);
opts.setReduceFunction(gloo::sum<float>);
gloo::allreduce(opts);
```

## 3. 实现路线

我们自底向上、每次只引入一个新概念，并保证每一步都能编译、测试通过：

| 步骤 | 主题 | 对应 gloo 源码 | 学习重点 |
|------|------|----------------|----------|
| 00 | 项目骨架 | CMakeLists.txt | 目录结构、测试框架、计划 |
| 01 | 基础设施 | common/error.h logging.h string.h | 异常层次、ENFORCE 宏 |
| 02 | Rendezvous Store | rendezvous/store.h hash_store file_store prefix_store | KV 存储、阻塞等待 key |
| 03 | Socket 与地址 | transport/tcp/socket.h address.h | 跨平台 socket、地址序列化 |
| 04 | 传输抽象与建连 | transport/{device,context,pair}.h、tcp/{device,listener,pair}.cc | Device/Context/Pair、主动/被动建连、序列号 |
| 05 | 数据通路 | transport/unbound_buffer.h、tcp/{pair,unbound_buffer,context}.cc | slot 匹配、异步 send/recv、recv-from-any、超时 |
| 06 | Context 与全连接 | context.h rendezvous/context.cc transport/context.cc | connectFullMesh 流程 |
| 07 | Slot 与规约函数 | types.h math.h | slot 位布局、类型擦除的规约函数 |
| 08 | Barrier 与 Broadcast | barrier.cc broadcast.cc | 传播屏障、二项树广播 |
| 09 | Allreduce（基础环） | allreduce.cc | reduce-scatter + allgather |
| 10 | Allreduce（流水线环） | allreduce.cc ring() | segment 切分、通信计算重叠 |
| 11 | Allgather / Gather / Scatter | allgather.cc gather.cc scatter.cc | 双 chunk 流水环、根节点模式 |
| 12 | Reduce / Alltoall | reduce.cc alltoall.cc | 环形 reduce、两两交换 |
| 13 | 多进程示例与基准 | examples/ benchmark/ | 真正的多进程运行、带宽测量 |
| 14 | 设计评审与修复 | — | 并发 bug、可移植性、模块边界、文档勘误 |

## 4. 与 gloo 的主要差异（有意简化）

| 方面 | gloo | mini-gloo |
|------|------|-----------|
| 传输 | TCP（epoll 事件循环）、ibverbs、libuv、TLS | 仅 TCP，每个 Pair 一个接收线程 |
| 收发协议 | 发送方/接收方先互发 NOTIFY 再传数据（零拷贝、不缓存） | 发送方直接发送（eager），接收方未就绪时先缓存 |
| 地址 | IPv4/IPv6 sockaddr_storage | 仅 IPv4 |
| CUDA | 支持 | 不支持 |
| 老式算法类 | AllreduceRing<T> 等模板类 | 只实现新式 Options + 函数 API |
| Store | File/Hash/Prefix/Redis | File/Hash/Prefix |

每一步的文档都会在“与 gloo 的差异”一节中具体说明。

## 5. 命名约定

- 目录 `mini_gloo/` 对应 gloo 的 `gloo/`，文件名尽量保持一致，方便对照。
- 命名空间 `mini_gloo`，宏前缀 `MG_`（对应 gloo 的 `GLOO_`）。
- 每步提交信息格式：`Step XX: <主题>`，并打标签 `step-XX`。
