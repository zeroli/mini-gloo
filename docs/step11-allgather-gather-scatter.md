# Step 11：Allgather / Gather / Scatter

## 目标

实现三个“只搬运、不计算”的集合操作：

| 文件 | 对应 gloo | 算法 |
|------|-----------|------|
| `allgather.h/.cc` | `gloo/allgather.h/.cc` | 双半段流水线环 |
| `gather.h/.cc` | `gloo/gather.h/.cc` | 所有 rank 直接发给 root |
| `scatter.h/.cc` | `gloo/scatter.h/.cc` | root 直接发给所有 rank |

```
            allgather                 gather (root=0)            scatter (root=0)
  r0: [A]  → [A B C]          r0: [A] → [A B C]          r0: [A B C] → [A]
  r1: [B]  → [A B C]          r1: [B]                    r1:         → [B]
  r2: [C]  → [A B C]          r2: [C]                    r2:         → [C]
```

## 1. Allgather：双半段流水线环

基本的环形 allgather：每一步把“上一步从左边收到的那一段”转发给右边，size-1 步后每个 rank 都拿到所有段。
这和 Step 09 allreduce 的第二阶段完全一样。

gloo 在此基础上把每个 rank 的数据**再分成两半**，交替处理，形成两级流水线：

```
迭代 i      0       1       2       3       4       5    ...  共 2*(size-1) 次
步 s=i/2    0       0       1       1       2       2
半 h=i&1    前半    后半    前半    后半    前半    后半
发送        seg[r]  seg[r]  seg[r-1] ...
接收        seg[r-1]...
```

- 第 i 次迭代发送 `segment[rank - s]` 的第 h 半，接收 `segment[rank - s - 1]` 的第 h 半；
- 第 s 步要发送的第 h 半，正是第 s-1 步（即第 i-2 次迭代）收到的同一半——所以第 i 次迭代开头要先 `waitSend/waitRecv`
  一次，等待第 i-2 次迭代完成；
- 效果：前半段在转发的同时，后半段还在接收，链路上始终有数据在流动。

细节：

- `in` 可选：不设置时认为自己的数据已经放在 output 的第 rank 段（原地）。
- 每个 rank 的字节数为奇数时两半不等长；只有 1 字节时前半为 0 字节——0 字节消息在 Step 05 中已支持，双方行为一致。
- send 和 recv 都挂在同一个 output buffer 上，偏移不同，分别用 waitSend / waitRecv 消费完成事件。

## 2. Gather：一次性发起所有接收

```cpp
// root
for i != root:  out->recv(i, slot, i * chunk, chunk);   // 先全部发起
memcpy(自己那段)
for i != root:  out->waitRecv();                         // 再统一等待
// 非 root
in->send(root, slot); in->waitSend();
```

这里充分体现了 UnboundBuffer 的设计价值：**同一个 buffer 上挂 size-1 个 recv**，分别来自不同 rank、写入不同偏移，
所有 rank 的数据可以并行到达；每次 `waitRecv` 消费一个完成事件，不关心完成顺序。

## 3. Scatter

与 gather 对称：root 有 size 个输入 buffer，先对所有其它 rank 发起 send，再拷贝自己那份，最后统一等待。

## 与 gloo 的差异

- gloo 还有 `allgatherv`、`gatherv`（每个 rank 贡献的长度可以不同），实现方式类似，留作练习。
- 省略了接收 `std::unique_ptr<UnboundBuffer>` 的 setter 重载。

## 测试

`test/gather_scatter_test.cc`：allgather size ∈ {1,2,3,4,7} × 每 rank 元素数 ∈ {1,2,3,1000,4097}；原地 allgather；
gather / scatter 遍历所有 root；参数校验。

## 思考题

1. gather 的 root 需要接收 (size-1)·S 字节，是一个瓶颈。用二项树实现 gather 能改善什么？代价是什么？
2. 如果 allgather 不分两半，而是分成 k 段做 k 级流水线，会有什么收益和代价？
3. 实现 allgatherv：每个 rank 的贡献长度不同，环形算法要如何调整偏移计算？
