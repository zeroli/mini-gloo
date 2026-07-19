/**
 * @file allreduce_ring.h
 * @brief Ring Allreduce 算法实现
 *
 * Allreduce 操作：
 *   将所有 rank 的输入数据通过归约函数合并，
 *   并将最终结果广播到所有 rank。
 *
 *   输入: 每个 rank 有一份数据 data[count]
 *   输出: 每个 rank 都获得 reduce(data_0, data_1, ..., data_{n-1})
 *
 * Ring Allreduce 算法：
 *   这是带宽最优的 allreduce 实现之一。
 *   核心思想是将数据分成 size 个 chunk，通过两个环形阶段完成：
 *
 *   阶段一：Reduce-Scatter（归约散射）
 *   ─────────────────────────────────────
 *   经过 (size-1) 轮通信后，每个 rank 拥有一个 chunk 的完整归约结果。
 *
 *   以 size=3, count=6 为例 (每个 chunk 有 2 个元素):
 *
 *   初始状态:
 *     rank 0: [A0 A1 | A2 A3 | A4 A5]  chunk 0,1,2
 *     rank 1: [B0 B1 | B2 B3 | B4 B5]
 *     rank 2: [C0 C1 | C2 C3 | C4 C5]
 *
 *   第 1 轮: rank i 发送 chunk[(i+1)%3] 给右邻居
 *     rank 0 发送 chunk 1 (A2,A3) → rank 1 接收并归约: chunk1 = B2+A2, B3+A3
 *     rank 1 发送 chunk 2 (B4,B5) → rank 2 接收并归约: chunk2 = C4+B4, C5+B5
 *     rank 2 发送 chunk 0 (C0,C1) → rank 0 接收并归约: chunk0 = A0+C0, A1+C1
 *
 *   第 2 轮: rank i 发送刚归约好的 chunk 给右邻居
 *     rank 0 发送 chunk 0 (A0+C0,...) → rank 1: chunk0 = B0+A0+C0,...
 *     rank 1 发送 chunk 1 (B2+A2,...) → rank 2: chunk1 = C2+B2+A2,...
 *     rank 2 发送 chunk 2 (C4+B4,...) → rank 0: chunk2 = A4+C4+B4,...
 *
 *   结果: 每个 rank 拥有一个 chunk 的完整归约
 *     rank 0 拥有 chunk 2 的完整归约
 *     rank 1 拥有 chunk 0 的完整归约
 *     rank 2 拥有 chunk 1 的完整归约
 *
 *   阶段二：Allgather（全收集）
 *   ─────────────────────────────────────
 *   经过 (size-1) 轮通信后，每个 rank 拥有所有 chunk 的完整归约结果。
 *
 *   每轮中，rank 将自己已有的完整 chunk 发给右邻居，
 *   同时从左邻居接收一个新的完整 chunk。
 *
 * 通信量分析：
 *   - Reduce-Scatter: 每轮每节点发送 N/size 数据，共 (size-1) 轮
 *   - Allgather: 同上
 *   - 总通信量: 2 * N * (size-1) / size
 *   - 这是理论最优！与 size 几乎无关
 *
 * 与简单的 Reduce + Broadcast 对比：
 *   - 简单方案: N + N = 2N（不随 size 减少）
 *   - Ring: 2N * (size-1)/size ≈ 2N（但是分散在所有链路上）
 *   - Ring 的优势在于所有链路并行利用，不存在瓶颈节点
 */

#pragma once

#include <cstring>
#include <memory>
#include <vector>

#include "algorithm.h"
#include "reduce_ops.h"

namespace mini_gloo {

/**
 * @class AllreduceRing
 * @brief Ring Allreduce 算法
 * @tparam T 数据元素类型
 *
 * 使用示例：
 * @code
 *   std::vector<float> data(1024, rank);  // 每个 rank 有不同数据
 *   AllreduceRing<float> algo(context, data.data(), 1024, makeSum<float>());
 *   algo.run();
 *   // 现在 data 包含所有 rank 数据的和
 * @endcode
 */
template <typename T>
class AllreduceRing : public Algorithm {
 public:
  /**
   * @brief 构造 Ring Allreduce 算法
   * @param context 集体通信上下文
   * @param data 输入/输出数据缓冲区（in-place: 结果覆盖输入）
   * @param count 数据元素个数
   * @param fn 归约函数
   */
  AllreduceRing(std::shared_ptr<Context> context, T* data, size_t count,
                ReduceFunction fn)
      : Algorithm(context), data_(data), count_(count), fn_(fn) {
    // 分配临时缓冲区（用于接收数据）
    // 大小为一个 chunk = count / size（向上取整处理不整除情况）
    chunkSize_ = (count_ + size_ - 1) / size_;
    recvBuf_.resize(chunkSize_);
  }

  /**
   * @brief 执行 Ring Allreduce
   *
   * 完整执行流程：
   * 1. Reduce-Scatter 阶段
   * 2. Allgather 阶段
   */
  void run() override {
    if (size_ == 1) {
      // 只有一个 rank，无需通信
      return;
    }

    auto leftPair = getLeftPair();
    auto rightPair = getRightPair();

    // ============================================================
    // 阶段一: Reduce-Scatter
    // ============================================================
    // 经过 (size-1) 轮后，每个 rank 拥有一个 chunk 的完整归约结果
    //
    // 在每一轮 r 中:
    //   - 当前 rank 发送 sendChunkIdx 处的 chunk 给右邻居
    //   - 当前 rank 从左邻居接收数据到 recvChunkIdx 处的 chunk，并归约
    //
    // chunk 索引的计算：
    //   sendChunkIdx = (rank - r + size) % size
    //   recvChunkIdx = (rank - r - 1 + size) % size
    //
    // 这确保了 (size-1) 轮后，每个 rank 拥有的完整 chunk 正好错开分布。

    for (int r = 0; r < size_ - 1; r++) {
      // 计算本轮发送和接收的 chunk 索引
      int sendChunkIdx = (rank_ - r + size_) % size_;
      int recvChunkIdx = (rank_ - r - 1 + size_) % size_;

      // 计算 chunk 在数据中的偏移和实际大小
      size_t sendOffset = sendChunkIdx * chunkSize_;
      size_t recvOffset = recvChunkIdx * chunkSize_;

      // 处理最后一个 chunk 可能不满的情况
      size_t sendCount = std::min(chunkSize_, count_ - sendOffset);
      size_t recvCount = std::min(chunkSize_, count_ - recvOffset);

      // 发送当前 chunk 给右邻居
      // 注意：使用 slot_ 作为通信标识，避免与其他算法实例冲突
      rightPair->send(data_ + sendOffset, sendCount * sizeof(T), slot_);

      // 从左邻居接收数据到临时缓冲区
      leftPair->recv(recvBuf_.data(), recvCount * sizeof(T), slot_);

      // 将接收到的数据归约到本地对应 chunk
      // dst[i] = fn(dst[i], src[i])
      fn_(data_ + recvOffset, recvBuf_.data(), recvCount);
    }

    // 此时，每个 rank 拥有一个 chunk 的完整归约结果：
    //   rank i 拥有 chunk[(i+1) % size] 的完整结果

    // ============================================================
    // 阶段二: Allgather
    // ============================================================
    // 经过 (size-1) 轮后，每个 rank 拥有所有 chunk 的完整归约结果
    //
    // 与 Reduce-Scatter 类似，但不再做归约，而是直接覆盖。
    // 每轮发送自己已有的完整 chunk，接收一个新的完整 chunk。

    for (int r = 0; r < size_ - 1; r++) {
      // Allgather 阶段的 chunk 索引偏移不同
      int sendChunkIdx = (rank_ - r + 1 + size_) % size_;
      int recvChunkIdx = (rank_ - r + size_) % size_;

      size_t sendOffset = sendChunkIdx * chunkSize_;
      size_t recvOffset = recvChunkIdx * chunkSize_;

      size_t sendCount = std::min(chunkSize_, count_ - sendOffset);
      size_t recvCount = std::min(chunkSize_, count_ - recvOffset);

      // 发送已完成的 chunk 给右邻居
      rightPair->send(data_ + sendOffset, sendCount * sizeof(T), slot_);

      // 从左邻居接收完整 chunk，直接写入最终位置（覆盖，不归约）
      leftPair->recv(data_ + recvOffset, recvCount * sizeof(T), slot_);
    }

    // 完成！data_ 中现在包含所有 rank 数据的归约结果
  }

 private:
  T* data_;           ///< 输入/输出数据缓冲区
  size_t count_;      ///< 数据元素总数
  size_t chunkSize_;  ///< 每个 chunk 的元素数
  ReduceFunction fn_; ///< 归约函数
  std::vector<T> recvBuf_;  ///< 接收临时缓冲区
};

}  // namespace mini_gloo
