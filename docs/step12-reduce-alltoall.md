# Step 12：Reduce 与 Alltoall

## 目标

| 文件 | 对应 gloo | 算法 |
|------|-----------|------|
| `reduce.h/.cc` | `gloo/reduce.h/.cc` | 流水线环形 Reduce-Scatter + 把各 chunk 收集到 root |
| `alltoall.h/.cc` | `gloo/alltoall.h/.cc` | 错位两两交换 |

至此，gloo 新式 API 的主要集合操作全部实现：barrier、broadcast、allreduce、allgather、gather、scatter、reduce、alltoall。

## 1. Reduce

**观察**：allreduce = reduce-scatter + allgather。reduce 只要求 root 拿到结果，于是把第二阶段换成 gather：

```
Reduce-Scatter（与 Step 10 相同的流水线环）        Gather
  rank r 的第 r 个 chunk 变成完整结果      →     rank r 把第 r 个 chunk 直接发给 root
```

总通信量：每个 rank 发送约 `(N-1)/N·S`（reduce-scatter）+ `S/N`（gather），root 额外接收 `(N-1)/N·S`。
相比“二项树规约”，root 不需要做 log N 轮全量规约，规约计算被均摊到所有 rank 上。

与 allreduce 中 ring 的细节区别：

- **以 input 为基底**：规约写成 `out = in ⊕ tmp`，而不是 allreduce 中的 `out = out ⊕ tmp`。
  每个 segment 在本 rank 只被规约一次，所以不需要先把 input 拷贝到 output。
- **起头的 segment 从 input 发出**（前 spr 次迭代），之后从 output 发出；等待 send 时也要区分是哪个 buffer。
- **output 在所有 rank 上都必须设置**：非 root 也需要它作为工作区，但非 root 的 output 内容在结束后没有意义。
- gather 阶段用 `slot + 1`，与环上的消息隔离（gloo 复用同一个 slot，依赖 FIFO 也是正确的）。

### 与 gloo 的一个差异：迭代次数

gloo 的 `reduce.cc` 中发起操作的迭代次数是 `numSegments - 2`，而 `allreduce.cc` 是 `numSegments - numSegmentsPerRank`。
当 spr = 2 时两者相同；当 spr > 2 时，前者会多出若干次迭代。按 Step 10 的推导，rank c 在第 `numSegments - 2·spr + j`
次迭代就已收齐第 c 个 chunk 的所有 segment，多出的迭代只会把数据写进“不会被使用”的位置。
mini-gloo 采用与 allreduce 相同的 `numSegments - numSegmentsPerRank`。（建议你动手推导验证这一点。）

## 2. Alltoall

把每个 rank 的 input 分成 N 段，rank i 的第 j 段发给 rank j，放在 rank j 的 output 第 i 段——相当于对一个
N×N 的分块矩阵做**转置**（MoE 模型中的 token 分发就是 alltoall）。

```cpp
memcpy(自己的那一段);
for i in 1..N-1:
    send(rank + i)   第 (rank+i) 段
    recv(rank - i)   放进第 (rank-i) 段
统一 waitSend / waitRecv
```

**错位**：第 i 轮所有 rank 都发给“自己 + i”，于是每一轮中每个 rank 恰好被一个 rank 发送、也只发给一个 rank，
不会出现所有人同时向 rank 0 发送的“incast”拥塞。所有操作先全部发起再等待，充分利用全连接。

## 测试

`test/reduce_alltoall_test.cc`：reduce size ∈ {1,2,3,4,6} × 元素数 ∈ {1,5,1000,54321} × 所有 root（并检查 input 未被修改）；
原地 reduce + `maxSegmentSize ∈ {4,64,1MB}`；alltoall size ∈ {1,2,3,5} 的转置正确性；非法大小。

## 思考题

1. 用 Step 10 的推导证明：reduce 中 rank c 在结束 reduce-scatter 时，output 的第 c 个 chunk 恰好包含所有 rank 的贡献，且每个 rank 只被加了一次。
2. alltoall 中如果不错位（第 i 轮所有 rank 都发给 rank i），会有什么问题？
3. 实现 alltoallv（每对 rank 之间的数据量不同）。
