# Step 13：多进程示例与基准测试

## 目标

前面所有测试都是“一个进程里用线程模拟多个 rank”。本步让 mini-gloo 以真正的**多进程**方式运行，并测量性能：

| 文件 | 说明 |
|------|------|
| `examples/demo.cc` | 每个进程一个 rank：FileStore rendezvous → barrier / broadcast / allreduce / allgather / reduce 并校验 |
| `examples/launch.ps1`、`launch.sh` | 一键在本机启动 N 个进程 |
| `examples/run_multiprocess.cmake` | ctest 用的多进程冒烟测试 `multiprocess_demo` |
| `benchmark/benchmark.cc` | allreduce 基准：线程模式 / 进程模式，对比 `ring` 与 `ring_simple` |

对应 gloo 的 `gloo/examples/`（如 `example1.cc`）和 `gloo/benchmark/`。

## 1. 一个完整的 mini-gloo 程序

```cpp
auto store   = std::make_shared<rendezvous::FileStore>("/tmp/rdzv");   // 共享目录
auto device  = transport::tcp::CreateDevice(attr);                     // 监听本机地址
auto context = std::make_shared<rendezvous::Context>(rank, size);
context->connectFullMesh(store, device);                               // 两两建连

AllreduceOptions opts(context);
opts.setOutput(data.data(), data.size());
opts.setReduceFunction(&sum<float>);
allreduce(opts);
```

这几行代码串起了全部 13 步：Store（02）→ Device/Listener/Pair（03-05）→ Context（06）→ Slot/规约函数（07）→ 集合算法（08-12）。

## 2. 运行多进程示例

```powershell
# Windows
.\examples\launch.ps1 -Size 4
```

```bash
# Linux / macOS
./examples/launch.sh 4
```

手动启动（例如在多台机器上，DIR 为 NFS 共享目录，HOST 为本机在集群中的 IP）：

```bash
mini_gloo_demo --rank 0 --size 2 --store DIR --host HOST0
mini_gloo_demo --rank 1 --size 2 --store DIR --host HOST1
```

注意：每次运行都要使用**空目录**。FileStore 的 key 只能写一次，如果目录里残留着上次运行的文件：
- 每个 rank 在 `set` 自己的地址时会立即失败（`EnforceNotMet: Key already set`）；
- 在此之前，其它 rank 可能已经读到了上次运行留下的旧地址，并尝试连接一个早已不存在的端口。

## 3. ctest 中的多进程测试

CMake 的 `execute_process` 可以接收多个 `COMMAND`，它们会作为**管道同时启动**。我们借用这一点并发启动 N 个 demo 进程，
用 `RESULTS_VARIABLE` 拿到每个进程的退出码：

```cmake
execute_process(COMMAND demo --rank 0 ...  COMMAND demo --rank 1 ...  RESULTS_VARIABLE results)
```

这样无需 Python/Shell，即可跨平台地在 `ctest` 中做真正的多进程测试。

## 4. 基准测试

```bash
mini_gloo_benchmark --size 4 --algorithm ring        --max-bytes 16777216
mini_gloo_benchmark --size 4 --algorithm ring_simple --max-bytes 16777216
# 进程模式：
mini_gloo_benchmark --rank R --size N --store DIR
```

指标（与 NCCL tests 的约定相同）：

- `algbw = 数据量 / 耗时`
- `busbw = algbw × 2(N-1)/N`：环形 allreduce 中每个 rank 实际收发 `2(N-1)/N × 数据量`，busbw 反映链路利用率，可以直接与网卡带宽比较。

在一台 Windows 笔记本上（线程模式，4 rank，回环网络）的一组示例结果：

```
# ring                                      # ring_simple
   bytes   avg(us)  busbw(GB/s)                bytes   avg(us)  busbw(GB/s)
    1024     475.7     0.003                    1024     314.4     0.005
 1048576    2465.8     0.638                 1048576    2274.3     0.692
16777216   46387.6     0.543                16777216   49235.3     0.511
```

如何解读：

- **小消息由延迟主导**：流水线 ring 至少有 2N 个 segment，迭代次数比基础版多，小消息反而更慢。
  这就是 gloo 提供 BCube（递归减半/倍增）等低延迟算法、而 NCCL 会针对不同大小切换算法的原因。
- **大消息**：流水线版本的优势来自“规约与通信重叠”和“临时内存小”；在本机回环上，瓶颈主要是内存拷贝和
  内核 TCP 栈，而不是网络，差距不会很明显。在真实网络上（带宽远低于内存带宽），差距会更大。
- mini-gloo 的 eager 协议在 recv 晚于数据到达时多一次拷贝，同步发送也限制了发送端的重叠（见 Step 05）。

## 5. 后续可以做的练习

1. 实现 BCube / recursive halving-doubling allreduce，并用基准对比小消息延迟。
2. 实现 gloo 的 rendezvous 协议（NOTIFY_SEND_READY / NOTIFY_RECV_READY），对比内存占用。
3. 把接收线程换成 epoll（Linux）事件循环，观察 rank 数增加时的线程数和性能。
4. 实现 allgatherv / gatherv / alltoallv。
5. 实现一个基于 TCP 的 Store（类似 PyTorch 的 TCPStore），去掉对共享文件系统的依赖。
