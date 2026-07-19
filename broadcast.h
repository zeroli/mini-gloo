/**
 * @file broadcast.h
 * @brief Broadcast 算法实现（One-to-All）
 *
 * Broadcast 操作：
 *   将 root rank 的数据广播到所有其他 rank。
 *
 *   输入: root rank 拥有数据 data[count]
 *   输出: 所有 rank 都拥有 root 的数据副本
 *
 * 算法选择：
 *   - One-to-All: root 依次发送给每个其他 rank（简单但非最优）
 *   - 树形广播: O(log N) 轮完成（更优但实现复杂）
 *   - 环形广播: 类似流水线，适合大消息
 *
 * 本实现使用最简单的 One-to-All 方案：
 *   - root 向每个非 root rank 发送完整数据
 *   - 非 root rank 从 root 接收数据
 *
 * 时间复杂度: O(N * (size-1))，其中 N 是数据大小
 * 在生产环境中通常使用树形或分段流水线优化。
 *
 * 在真实 Gloo 中：
 *   - BroadcastOneToAll 类实现此逻辑
 *   - 还有基于 NCCL 的 GPU 广播实现
 *   - 支持多缓冲区（一次广播多个 buffer）
 */

#pragma once

#include <cstring>
#include <memory>
#include <vector>

#include "algorithm.h"

namespace mini_gloo {

/**
 * @class Broadcast
 * @brief One-to-All Broadcast 算法
 * @tparam T 数据元素类型
 *
 * 使用示例：
 * @code
 *   std::vector<float> data(1024);
 *   if (rank == 0) {
 *     // 只有 root 需要填充数据
 *     std::iota(data.begin(), data.end(), 0);
 *   }
 *   Broadcast<float> algo(context, data.data(), 1024, 0);  // root=0
 *   algo.run();
 *   // 所有 rank 的 data 都等于 rank 0 的原始数据
 * @endcode
 */
template <typename T>
class Broadcast : public Algorithm {
 public:
  /**
   * @brief 构造 Broadcast 算法
   * @param context 集体通信上下文
   * @param data 数据缓冲区（root: 输入；其他: 输出）
   * @param count 数据元素个数
   * @param root 广播源 rank
   */
  Broadcast(std::shared_ptr<Context> context, T* data, size_t count, int root)
      : Algorithm(context), data_(data), count_(count), root_(root) {}

  /**
   * @brief 执行 Broadcast
   *
   * - root rank: 向所有其他 rank 发送数据
   * - 非 root rank: 从 root 接收数据
   */
  void run() override {
    if (size_ == 1) return;

    size_t bytes = count_ * sizeof(T);

    if (rank_ == root_) {
      // Root: 向每个非 root rank 发送完整数据
      // 在真实 Gloo 中，这里会使用非阻塞发送来并行化
      for (int i = 0; i < size_; i++) {
        if (i == rank_) continue;
        auto pair = getPair(i);
        pair->send(data_, bytes, slot_);
      }
    } else {
      // 非 root: 从 root 接收数据
      auto pair = getPair(root_);
      pair->recv(data_, bytes, slot_);
    }
  }

 private:
  T* data_;       ///< 数据缓冲区
  size_t count_;  ///< 元素个数
  int root_;      ///< 广播源 rank
};

}  // namespace mini_gloo
