# Mini-Gloo: 简化版 Gloo 集体通信库原型

## 设计文档

### 1. 概述

Mini-Gloo 是基于 [Gloo](https://github.com/facebookincubator/gloo) 源码的简化原型实现，
旨在展示分布式集体通信库的核心设计思想。它保留了 Gloo 的关键抽象层次，但去除了
生产环境中的复杂性（如 CUDA 支持、RDMA 传输、多种算法变体等）。

### 2. 架构设计

```
┌─────────────────────────────────────────────────────────┐
│                    应用层 (Application)                    │
│   allreduce / broadcast / barrier / allgather ...        │
├─────────────────────────────────────────────────────────┤
│                   算法层 (Algorithm)                       │
│   Ring / One-to-All / All-to-All 等拓扑实现              │
├─────────────────────────────────────────────────────────┤
│                   上下文层 (Context)                       │
│   管理 rank、size、slot 分配、Pair 连接                   │
├─────────────────────────────────────────────────────────┤
│                  传输层 (Transport)                        │
│   Device → Context → Pair → Buffer 抽象                  │
├─────────────────────────────────────────────────────────┤
│                  集合点层 (Rendezvous)                     │
│   Store (KV存储) + 地址交换 + 全连接建立                  │
└─────────────────────────────────────────────────────────┘
```

### 3. 核心概念

#### 3.1 传输层抽象 (Transport Layer)

```mermaid
classDiagram
    class Device {
        <<abstract>>
        +createContext(rank, size) Context
        +str() string
    }
    class Context {
        <<abstract>>
        +createPair(rank) Pair
        +getPair(rank) Pair
    }
    class Pair {
        <<abstract>>
        +connect(address) void
        +send(data, size, slot) void
        +recv(data, size, slot) void
        +getAddress() Address
    }
    Device --> Context : creates
    Context --> Pair : manages
```

- **Device**: 传输设备工厂，负责创建传输上下文。在真实 Gloo 中有 TCP、UV、IB 等实现。
- **Context**: 传输上下文，管理与所有其他 rank 的 Pair 连接。
- **Pair**: 代表两个 rank 之间的双向通信通道，支持 send/recv 操作。
- **Buffer**: 注册的内存区域，用于零拷贝传输（简化版中未单独实现）。

#### 3.2 上下文 (gloo::Context)

`Context` 是整个库的核心入口点：
- 持有当前进程的 `rank`（编号）和 `size`（总进程数）
- 管理 slot 分配（避免并发集体操作冲突）
- 提供对 transport pair 的访问

#### 3.3 集合点 (Rendezvous)

进程间建立连接的引导机制：
1. 每个 rank 将自己的传输地址写入共享 Store
2. 每个 rank 从 Store 读取其他所有 rank 的地址
3. 创建 Pair 并互相连接，形成全连接拓扑

Store 实现可以是文件系统、Redis、或进程内 HashMap。

#### 3.4 集体算法 (Collective Algorithms)

所有集体操作继承自 `Algorithm` 基类，主要算法：

| 操作 | 算法 | 描述 |
|------|------|------|
| Allreduce | Ring | 环形归约+广播，每个节点只与左右邻居通信 |
| Broadcast | One-to-All | 从 root 向所有节点发送数据 |
| Barrier | All-to-All | 所有节点互相确认到达同步点 |
| Allgather | Ring | 环形收集所有节点数据 |

### 4. Ring Allreduce 算法详解

Ring Allreduce 分两个阶段，每个阶段 `size-1` 轮：

```
阶段一: Reduce-Scatter (归约分散)
─────────────────────────────────
将数据逻辑分成 size 个 chunk。
每轮中，rank i 将 chunk[(i-round) % size] 发给右邻居，
同时从左邻居接收并归约。
最终每个 rank 拥有一个完整归约的 chunk。

阶段二: Allgather (全收集)
─────────────────────────────────
每轮中，rank i 将已完成的 chunk 发给右邻居，
同时从左邻居接收新的完整 chunk。
最终每个 rank 拥有完整的归约结果。
```

**时间复杂度**: O(N * (size-1) / size) — 通信量与进程数近似线性无关

### 5. 文件结构

```
mini_gloo/
├── README.md              # 本设计文档
├── CMakeLists.txt         # 构建配置
├── transport/
│   ├── transport.h        # 传输层抽象接口
│   └── tcp_transport.h    # TCP 传输实现 (模拟)
├── store.h                # 集合点 Store 抽象与实现
├── context.h              # gloo::Context 核心类
├── algorithm.h            # Algorithm 基类
├── allreduce_ring.h       # Ring Allreduce 算法实现
├── broadcast.h            # Broadcast 算法实现
├── barrier.h              # Barrier 算法实现
├── allgather_ring.h       # Ring Allgather 算法实现
├── reduce_ops.h           # 归约操作定义
└── example.cpp            # 完整使用示例 (多线程模拟多进程)
```

### 6. 与完整 Gloo 的差异

| 特性 | 完整 Gloo | Mini-Gloo |
|------|-----------|-----------|
| 传输后端 | TCP, UV, IB/RDMA | 模拟 TCP (进程内队列) |
| CUDA 支持 | 完整 | 无 |
| 算法变体 | Ring, BCube, Halving-Doubling | 仅 Ring |
| Buffer 管理 | UnboundBuffer, 零拷贝 | 简单内存拷贝 |
| 错误处理 | 超时、重试、异常 | 基本异常 |
| 异步操作 | 支持 | 仅同步 |
| 多设备/多 slot | 支持 | 简化单 slot |

### 7. 编译与运行

```bash
cd mini_gloo
mkdir build && cd build
cmake ..
cmake --build .
./mini_gloo_example
```

### 8. 设计要点总结

1. **分层解耦**: 传输、算法、控制面完全分离，易于扩展
2. **Slot 机制**: 为每个集体操作分配唯一标识，支持并发
3. **Ring 拓扑**: 仅需与邻居通信，带宽利用最优
4. **Store 抽象**: 将连接建立与具体发现机制解耦
5. **Type Erasure**: 归约函数使用 void* 避免模板膨胀
