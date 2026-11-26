# Step 10：Allreduce（gloo 的分段流水线环形算法 + 多本地 buffer）

## 目标

把 Step 09 的基础环升级为 gloo 实际使用的 `ring()`，并支持“每个进程有多个本地 buffer”：

| 新增/变化 | 对应 gloo |
|-----------|-----------|
| `Algorithm::RING`（默认）：分段 + 双缓冲流水线 | `gloo/allreduce.cc` 中的 `ring()` |
| `setMaxSegmentSize()`，默认 1MB | `AllreduceOptionsImpl::maxSegmentSize` |
| `setInputs/setOutputs`：多个本地输入/输出 | `genLocalReduceFunction` / `genLocalBroadcastFunction` |
| `Algorithm::RING_SIMPLE`：保留 Step 09 的基础版，便于对照 | （gloo 无） |

## 1. 基础版的问题

```
基础版每一步:   [====== 收 chunk ======][== 规约 ==][====== 收 chunk ======][== 规约 ==]
                                         ↑ 网络空闲                          ↑ 网络空闲
```

- 网络传输和 CPU 规约**串行**，规约期间网络空闲；
- 一个 chunk 是 S/N 字节，临时 buffer 也要这么大（S=1GB、N=4 时就是 256MB）。

## 2. 分段（segment）

把数据切成 `numSegments` 个 segment，每个 rank“拥有”连续的 `numSegmentsPerRank`（简称 spr）个：

```cpp
maxSegmentBytes = elementSize * max(1, maxSegmentSize / elementSize);   // 元素大小的整数倍
numSegments     = roundUp(max(ceil(totalBytes / maxSegmentBytes), 2 * size), size);
segmentBytes    = roundUp(ceil(totalBytes / numSegments), elementSize);
```

- 至少 `2 * size` 个：每个 rank 至少 2 个 segment，流水线才能让一个在传输、另一个在规约；
- 向上取整到 `size` 的倍数：每个 rank 执行**完全对称**的迭代次数；
- 由于向上取整，`numSegments * segmentBytes` 可能大于 `totalBytes`：末尾的 segment 可能不完整甚至为空，
  代码用**有符号长度** `min(segmentBytes, totalBytes - offset)` 表示，`<= 0` 时跳过这次收发（双方算出的结果一致）。

## 3. 双缓冲流水线

```
迭代 i:    0     1     2     3     4    ...   K    K+1        (K = numSegments - spr)
发起:     s0    s1    s2    s3    s4   ...   --    --
等待+规约:             s0    s1    s2   ...  sK-2  sK-1
tmp 槽:   [0]   [1]   [0]   [1]   [0]
```

- 第 i 次迭代：先处理第 i-2 次发起的操作（等待 recv、规约、等待 send），再发起第 i 个 segment 的 recv/send；
- 接收进 `tmp` 的第 `i & 1` 个槽，第 i+2 次迭代复用同一个槽之前，一定已经在本次迭代开头等待并消费掉了它；
- 共 `K + 2` 次迭代，最后 2 次只“排空”流水线。

于是“等待 segment i 的网络数据”与“规约 segment i-1”同时进行，临时内存只要 `2 * segmentBytes`（≤ 2MB）。

> 在 mini-gloo 中发送是同步的（Step 05），重叠主要发生在接收端：规约一个 segment 时，下一个 segment 的数据
> 正由接收线程写进 tmp 的另一个槽。在 gloo 中发送也是异步的，重叠更充分。

## 4. 下标（与 gloo 完全一致）

数据流向与 Step 09 相反：**发给 rank-1，从 rank+1 接收**。

| 阶段 | 第 i 次迭代发送的 segment | 接收的 segment |
|------|---------------------------|----------------|
| Reduce-Scatter | `(rank+1)*spr + i` | `(rank+2)*spr + i` |
| Allgather | `rank*spr + i` | `(rank+1)*spr + i` |

推导 Reduce-Scatter：我在第 i 次发送的 segment `(rank+1)*spr+i`，等于我在第 `i - spr` 次接收的 segment
`(rank+2)*spr + (i-spr)`；它在第 `i - spr + 2 ≤ i` 次迭代开头已经被规约（spr ≥ 2）。所以除了最初的 spr 个
（我“起头”的 chunk rank+1），我发出去的都是“已经叠加了右边邻居部分和”的 segment。
K = (size-1)·spr 次之后，rank r 的第 r 个 chunk 叠加了所有 rank 的贡献。Allgather 从这个 chunk 开始绕环。

## 5. 多个本地 buffer

一个进程可能有多份需要规约的数据（gloo 最初为一机多卡设计：每块 GPU 一份）。

```cpp
opts.setInputs({in0, in1, in2}, n);    // 本地 3 个输入
opts.setOutputs({out0, out1}, n);      // 本地 2 个输出
```

- **本地规约** `reduceInputs(offset, len)`：在把某段数据送上网络之前，先把本地所有输入的这一段规约到 `out[0]`；
  按 segment 粒度惰性执行，每个 segment 恰好执行一次（我起头的 chunk 在发送前做，其它 chunk 在收到邻居数据时做）。
- **本地广播** `broadcastOutputs(offset, len)`：某段最终结果确定后（收到或本来就持有），拷贝到其余 output。
- 只有一个 output 且没有 input 时，两者都是空操作；只有一个 input 时，本地规约就是 memcpy。

这种设计让本地规约/广播也被切成 segment 融入流水线，而不是在网络通信前后各做一次全量操作。

## 与 gloo 的差异

- gloo 还实现了 BCube 算法（`Algorithm::BCUBE`，按 size 的因式分解分组的超立方体算法，2 的幂时即递归减半/倍增），这里没有实现，留作练习。
- 多了 `RING_SIMPLE`，便于学习时对比。

## 测试

`test/allreduce_test.cc` 新增：所有 sum 测试同时跑 `RING` 和 `RING_SIMPLE`；`maxSegmentSize ∈ {8,10,100,4096}`
（大量 segment、上限不是元素大小倍数）；3 输入 2 输出的多 buffer；无输入多输出的原地多 buffer。

## 思考题

1. 为什么 numSegments 至少是 `2 * size` 而不是 `size`？如果每个 rank 只有 1 个 segment，流水线会怎样？
2. 设链路带宽为 B、规约速度为 R（字节/秒），基础版和流水线版完成 allreduce 的时间分别约为多少？
3. 试着实现 recursive halving/doubling（size 为 2 的幂时），并与环形算法比较小消息下的延迟。
