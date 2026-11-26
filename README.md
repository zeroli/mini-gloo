# mini-gloo

一步一步用 C++17 重新实现 [gloo](https://github.com/pytorch/gloo) 的核心功能，用于学习集合通信库的设计。

- 语言/构建：C++17 + CMake，零第三方依赖（自带极简测试框架）
- 传输层：真实 TCP socket，代码同时适配 Windows（Winsock）和 POSIX（Linux / macOS）。
  **目前只在 Windows + MinGW (GCC 16) 上编译和测试过**；Linux、macOS、MSVC 尚未验证。
- 每一步一个 git commit，并打上 `step-XX` 标签；每一步都有设计与实现文档

## 学习方式

```bash
git log --oneline            # 查看每一步的提交
git checkout step-03         # 切换到第 3 步结束时的代码
git diff step-02 step-03     # 查看第 3 步新增了什么
```

建议的阅读顺序：先看 [docs/plan.md](docs/plan.md) 了解整体路线，然后按步骤阅读 `docs/stepXX-*.md`，
对照文档中给出的 gloo 源码文件阅读原版实现，再看 mini-gloo 中对应的简化实现和测试。

## 步骤索引

| 步骤 | 文档 | 内容 |
|------|------|------|
| 00 | [step00-skeleton.md](docs/step00-skeleton.md) | 项目骨架、CMake、测试框架、整体计划 |
| 01 | [step01-common.md](docs/step01-common.md) | 错误层次、日志、ENFORCE 断言 |
| 02 | [step02-store.md](docs/step02-store.md) | Rendezvous Store：Hash / File / Prefix |
| 03 | [step03-socket-address.md](docs/step03-socket-address.md) | 跨平台 Socket、TCP 地址与序列号 |
| 04 | [step04-transport-connect.md](docs/step04-transport-connect.md) | Device / Context / Pair 抽象，TCP 主动/被动建连 |
| 05 | [step05-data-path.md](docs/step05-data-path.md) | UnboundBuffer 收发、slot 匹配、recv-from-any、超时与关闭 |
| 06 | [step06-context.md](docs/step06-context.md) | 顶层 Context、connectFullMesh、测试夹具 |
| 07 | [step07-slot-math.md](docs/step07-slot-math.md) | Slot 位布局、类型擦除的规约函数 |
| 08 | [step08-barrier-broadcast.md](docs/step08-barrier-broadcast.md) | Options API、传播屏障、二项树广播 |
| 09 | [step09-allreduce-ring.md](docs/step09-allreduce-ring.md) | 基础环形 Allreduce：Reduce-Scatter + Allgather |
| 10 | [step10-allreduce-pipeline.md](docs/step10-allreduce-pipeline.md) | gloo 的分段流水线环形 Allreduce、多本地 buffer |
| 11 | [step11-allgather-gather-scatter.md](docs/step11-allgather-gather-scatter.md) | 双半段流水线 Allgather、Gather、Scatter |
| 12 | [step12-reduce-alltoall.md](docs/step12-reduce-alltoall.md) | 环形 Reduce、错位 Alltoall |
| 13 | [step13-examples-benchmark.md](docs/step13-examples-benchmark.md) | 多进程示例、ctest 多进程测试、Allreduce 基准 |
| 14 | [step14-review-fixes.md](docs/step14-review-fixes.md) | 设计评审：并发 bug、connect 超时、SIGPIPE、Matcher 拆分、文档勘误 |

## 代码结构

```
mini_gloo/
├── common/        error.h logging.h string.h store.h        基础设施（Step 01-02）
├── rendezvous/    store hash_store file_store prefix_store  Store（Step 02）
│                  context                                   connectFullMesh（Step 06）
├── transport/     device context pair unbound_buffer address 传输层抽象（Step 03-05）
│   └── tcp/       net socket address listener device        TCP 实现（Step 03-05）
│                  context pair unbound_buffer matcher       （matcher 在 Step 14 从 context 拆出）
├── context.h      顶层通信组（Step 06）
├── types.h math.h Slot 与规约函数（Step 07）
├── ring_segments.h 环形算法的 segment 划分，allreduce / reduce 共用（Step 14）
└── barrier broadcast allreduce allgather gather scatter reduce alltoall   集合算法（Step 08-12）
test/              每个模块一个测试，fixture.h 用线程模拟多 rank
examples/          多进程示例与启动脚本（Step 13）
benchmark/         allreduce 基准（Step 13）
```

## 快速体验

```cpp
#include "mini_gloo/allreduce.h"
#include "mini_gloo/math.h"
#include "mini_gloo/rendezvous/context.h"
#include "mini_gloo/rendezvous/file_store.h"
#include "mini_gloo/transport/tcp/device.h"

auto store   = std::make_shared<mini_gloo::rendezvous::FileStore>("/tmp/rdzv");
auto device  = mini_gloo::transport::tcp::CreateDevice(mini_gloo::transport::tcp::attr());
auto context = std::make_shared<mini_gloo::rendezvous::Context>(rank, size);
context->connectFullMesh(store, device);

mini_gloo::AllreduceOptions opts(context);
opts.setOutput(data.data(), data.size());
opts.setReduceFunction(&mini_gloo::sum<float>);
mini_gloo::allreduce(opts);
```

```powershell
.\examples\launch.ps1 -Size 4                                  # Windows：启动 4 个进程
./examples/launch.sh 4                                         # Linux / macOS
build/benchmark/mini_gloo_benchmark --size 4 --algorithm ring  # 基准测试（线程模式）
```

## 构建与测试

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Windows + MinGW 示例：`cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=g++`。
