# Step 09：Allreduce（基础环形算法）

## 目标

实现分布式训练中最重要的集合操作 allreduce：所有 rank 的数据逐元素规约，结果出现在每个 rank 上。
本步先实现**容易理解的基础版环形算法**，Step 10 再升级为 gloo 实际使用的流水线版本。

| 文件 | 对应 gloo | 说明 |
|------|-----------|------|
| `allreduce.h` | `gloo/allreduce.h` | `AllreduceOptions`（内部 `AllreduceOptionsImpl`）|
| `allreduce.cc` | `gloo/allreduce.cc` | 入口 `allreduce()` + `ringSimple()` |

## 1. API

```cpp
AllreduceOptions opts(context);
opts.setInput(in.data(), n);              // 可选；不设置则对 output 原地规约
opts.setOutput(out.data(), n);
opts.setReduceFunction(mini_gloo::sum<float>);
opts.setTag(0);
allreduce(opts);
```

和 gloo 一样，选项数据放在 `detail::AllreduceOptionsImpl` 中，算法函数只接收 `const Impl&`。
这样算法实现（`ring`、Step 10 的流水线 `ring`）不依赖公共 API 的形态。

## 2. 为什么是环？

朴素做法：所有人把数据发给 rank 0，rank 0 规约后再广播。rank 0 要接收 (N-1)·S 字节、发送 (N-1)·S 字节，成为瓶颈。

环形算法把数据切成 N 块，每个 rank 只和左右邻居通信：

```
        ┌──────> rank1 ──────┐
      rank0                 rank2       每个 rank：发给右邻居 (rank+1)，从左邻居 (rank-1) 收
        └────── rank3 <──────┘
```

| 阶段 | 步数 | 每步每个 rank 收/发 |
|------|------|---------------------|
| Reduce-Scatter | N-1 | S/N |
| Allgather | N-1 | S/N |

每个 rank 的总通信量是 `2·(N-1)/N·S`，当 N 很大时趋近于 `2S`，**与 rank 数无关**——这就是“带宽最优”。

## 3. 两个阶段的下标推导

记 `chunk[i]` 为第 i 块（下标对 N 取模）。

**Reduce-Scatter**，第 s 步（s = 0 … N-2）：

- 发送 `chunk[r - s]` 给右邻居；
- 从左邻居接收 `chunk[r - s - 1]`（左邻居发的是它的 `chunk[(r-1) - s]`，正好对上），规约进自己的同一块。

第 s 步发送的 `chunk[r-s]` 恰好是第 s-1 步刚规约过的块，所以部分和沿着环不断累积。
N-1 步后，rank r 的 `chunk[r+1]` 包含了全部 N 个 rank 的贡献。

```
size=3，数据 [a_r b_r c_r]：
                         rank0            rank1            rank2
  初始                   a0 b0 c0         a1 b1 c1         a2 b2 c2
  s=0 (发 chunk[r])      .. .. c0+c2      a0+a1 .. ..      .. b1+b2 ..
  s=1 (发 chunk[r-1])    .. Σb ..         .. .. Σc         Σa .. ..
  → rank r 持有完整的 chunk[r+1]
```

**Allgather**，第 s 步：发送 `chunk[r + 1 - s]`（第 0 步是自己的完整块，之后是上一步刚收到的块），
从左邻居接收完整的 `chunk[r - s]` 直接写入 output。

## 4. 实现要点

- **分块**：`chunkOf` 把 elements 均分，前 `elements % N` 块多一个元素。elements < N 时有空块，
  双方都能算出长度为 0，于是**双方一致地跳过**这次收发。
- **先 recv 后 send**：先发起 recv，左邻居的数据到达时可以直接写进目标内存（Step 05 的快速路径）。
- **临时 buffer**：reduce-scatter 阶段收到的是“部分和”，不能直接覆盖 output，先收进 tmp 再 `reduce(out, out, tmp)`。
  allgather 阶段收到的是最终结果，直接收进 output。
- **两个阶段用不同 slot**：`slot` 和 `slot + 1`（Step 07 的 delta）。即使用同一个 slot 也正确（FIFO），但隔离更清晰。
- **非原地**：先把 input 拷贝到 output，之后全部在 output 上计算。
- **size == 1 / elements == 0**：直接返回。

## 5. 这个版本的不足（Step 10 解决）

每一步都是“通信 → 等待 → 计算 → 下一步”，**通信和规约计算是串行的**：收到一个 chunk 后 CPU 做规约时网络是空闲的；
而且一个 chunk 可能很大（S/N），需要同样大的临时 buffer。

## 测试

`test/allreduce_test.cc`：size ∈ {1,2,3,4,5,8} × elements ∈ {1,3,7,1000,1001,65543} × 原地/非原地；0 元素；
max/min/product；自定义规约函数（按位或）；同一 rank 两个线程不同 tag 并发；缺少规约函数报错。

## 思考题

1. 如果把 reduce-scatter 中的“发给右邻居”改成“发给左邻居”，下标公式要怎么改？
2. 环形算法的延迟（不考虑带宽）是多少轮？对于很小的消息（如 4 字节），环形算法还是好选择吗？
