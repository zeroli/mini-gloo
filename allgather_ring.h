/**
 * @file allgather_ring.h
 * @brief Ring Allgather 算法实现
 *
 * Allgather 操作：
 *   每个 rank 贡献一份数据，操作完成后每个 rank 都拥有所有 rank 的数据拼接。
 *
 *   输入: rank i 贡献 sendData[sendCount] (每个 rank 数据大小相同)
 *   输出: 每个 rank 获得 [data_0 | data_1 | ... | data_{size-1}]
 *
 * 与 Allreduce 的区别：
 *   - Allreduce: 多份数据归约为一份，所有 rank 得到相同的归约结果
 *   - Allgather: 多份数据拼接，所有 rank 得到完整的拼接数据
 *
 * Ring Allgather 算法：
 *   总共 (size-1) 轮，每轮中：
 *   - 每个 rank 将上一轮刚收到的数据段发送给右邻居
 *   - 同时从左邻居接收一个新的数据段
 *
 *   以 size=3 为例 (每个 rank 贡献 chunk 大小的数据):
 *
 *   初始状态: output 中自己的位置已有数据
 *     rank 0: [A | _ | _]
 *     rank 1: [_ | B | _]
 *     rank 2: [_ | _ | C]
 *
 *   第 1 轮: 每个 rank 发送自己的 chunk 给右邻居
 *     rank 0 发送 chunk 0 (A) → rank 1: [A | B | _]
 *     rank 1 发送 chunk 1 (B) → rank 2: [_ | B | C]
 *     rank 2 发送 chunk 2 (C) → rank 0: [A | _ | C]
 *
 *   第 2 轮: 每个 rank 发送刚收到的 chunk 给右邻居
 *     rank 0 发送 chunk 2 (C) → rank 1: [A | B | C] ✓
 *     rank 1 发送 chunk 0 (A) → rank 2: [A | B | C] ✓
 *     rank 2 发送 chunk 1 (B) → rank 0: [A | B | C] ✓
 *
 * 通信量: N * (size-1) / size (每轮每节点发送 N/size)
 */

#pragma once

#include <cstring>
#include <memory>
#include <vector>

#include "algorithm.h"

namespace mini_gloo {

/**
 * @class AllgatherRing
 * @brief Ring Allgather 算法
 * @tparam T 数据元素类型
 *
 * 使用示例：
 * @code
 *   size_t perRank = 100;
 *   std::vector<float> sendBuf(perRank, rank);  // 每个 rank 贡献 100 个元素
 *   std::vector<float> recvBuf(perRank * size);  // 输出: 所有 rank 的数据
 *
 *   AllgatherRing<float> algo(context, sendBuf.data(), recvBuf.data(), perRank);
 *   algo.run();
 *   // recvBuf = [rank0的数据 | rank1的数据 | ... | rankN的数据]
 * @endcode
 */
template <typename T>
class AllgatherRing : public Algorithm {
 public:
  /**
   * @brief 构造 Ring Allgather 算法
   * @param context 集体通信上下文
   * @param sendData 本 rank 的输入数据
   * @param recvData 输出缓冲区（大小 = perRankCount * size）
   * @param perRankCount 每个 rank 贡献的元素个数
   */
  AllgatherRing(std::shared_ptr<Context> context, const T* sendData,
                T* recvData, size_t perRankCount)
      : Algorithm(context),
        sendData_(sendData),
        recvData_(recvData),
        perRankCount_(perRankCount) {}

  /**
   * @brief 执行 Ring Allgather
   *
   * 步骤：
   * 1. 将本 rank 的数据复制到输出缓冲区的对应位置
   * 2. 执行 (size-1) 轮环形传递
   */
  void run() override {
    if (size_ == 1) {
      // 单 rank: 直接复制输入到输出
      std::memcpy(recvData_, sendData_, perRankCount_ * sizeof(T));
      return;
    }

    auto leftPair = getLeftPair();
    auto rightPair = getRightPair();

    // 步骤 1: 将自己的数据放到输出缓冲区的正确位置
    // 输出布局: [rank0的数据 | rank1的数据 | ... | rankN的数据]
    std::memcpy(recvData_ + rank_ * perRankCount_, sendData_,
                perRankCount_ * sizeof(T));

    // 步骤 2: (size-1) 轮环形传递
    for (int r = 0; r < size_ - 1; r++) {
      // 本轮发送的 chunk 索引:
      //   第 0 轮: 发送自己的 chunk (rank_)
      //   第 1 轮: 发送上轮收到的 chunk
      int sendChunkIdx = (rank_ - r + size_) % size_;
      int recvChunkIdx = (rank_ - r - 1 + size_) % size_;

      size_t sendOffset = sendChunkIdx * perRankCount_;
      size_t recvOffset = recvChunkIdx * perRankCount_;
      size_t bytes = perRankCount_ * sizeof(T);

      // 发送给右邻居
      rightPair->send(recvData_ + sendOffset, bytes, slot_);

      // 从左邻居接收
      leftPair->recv(recvData_ + recvOffset, bytes, slot_);
    }

    // 完成！recvData_ 包含所有 rank 的数据
  }

 private:
  const T* sendData_;     ///< 本 rank 的输入数据
  T* recvData_;           ///< 输出缓冲区 (size * perRankCount)
  size_t perRankCount_;   ///< 每个 rank 贡献的元素数
};

}  // namespace mini_gloo
