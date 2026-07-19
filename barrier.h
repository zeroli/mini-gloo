/**
 * @file barrier.h
 * @brief Barrier 同步算法实现
 *
 * Barrier 操作：
 *   所有 rank 到达 barrier 点后才能继续执行。
 *   这是纯同步原语，不传输用户数据。
 *
 * 典型用途：
 *   - 确保所有 rank 完成初始化后再开始计算
 *   - 在多轮迭代之间同步
 *   - 确保所有 rank 完成文件写入后再读取
 *
 * 算法实现 (All-to-One-to-All):
 *   1. 所有非 root rank 向 root 发送一个字节（"我到了"）
 *   2. root 收到所有通知后，向所有 rank 发送一个字节（"大家都到了"）
 *   3. 所有 rank 收到 root 的通知后继续执行
 *
 * 时间复杂度: O(size)
 * 更优的实现可以使用蝶形 (butterfly) 模式达到 O(log(size))
 *
 * 在真实 Gloo 中有两种实现：
 *   - BarrierAllToOne: 如上所述（本文件实现的方案）
 *   - BarrierAllToAll: 每对 rank 互发一字节（更对称但消息更多）
 */

#pragma once

#include <memory>

#include "algorithm.h"

namespace mini_gloo {

/**
 * @class Barrier
 * @brief All-to-One-to-All Barrier 实现
 *
 * 使用示例：
 * @code
 *   // 所有 rank 执行:
 *   Barrier barrier(context);
 *   barrier.run();
 *   // 到达这里意味着所有 rank 都已通过 barrier
 * @endcode
 */
class Barrier : public Algorithm {
 public:
  explicit Barrier(std::shared_ptr<Context> context)
      : Algorithm(context) {}

  /**
   * @brief 执行 Barrier 同步
   *
   * 协议：
   *   Phase 1 (Gather): 非 root → root 发送通知
   *   Phase 2 (Scatter): root → 所有非 root 发送确认
   *
   * root 固定为 rank 0（可配置但简化版使用默认值）
   */
  void run() override {
    if (size_ == 1) return;

    const int root = 0;
    char dummy = 0;  // Barrier 不传输有意义的数据

    if (rank_ == root) {
      // Phase 1: Root 等待所有其他 rank 的到达通知
      for (int i = 1; i < size_; i++) {
        auto pair = getPair(i);
        pair->recv(&dummy, sizeof(dummy), slot_);
      }

      // 到这里说明所有 rank 都已到达 barrier

      // Phase 2: Root 通知所有其他 rank 可以继续
      for (int i = 1; i < size_; i++) {
        auto pair = getPair(i);
        pair->send(&dummy, sizeof(dummy), slot_);
      }
    } else {
      // 非 root:
      // Phase 1: 通知 root 我已到达
      auto pair = getPair(root);
      pair->send(&dummy, sizeof(dummy), slot_);

      // Phase 2: 等待 root 的继续信号
      pair->recv(&dummy, sizeof(dummy), slot_);
    }
  }
};

}  // namespace mini_gloo
