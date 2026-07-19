/**
 * @file algorithm.h
 * @brief 集体通信算法基类
 *
 * 所有集体通信算法都继承自 Algorithm 基类。
 *
 * 设计模式：模板方法 (Template Method)
 *   - 基类提供公共的初始化逻辑和辅助方法
 *   - 子类实现具体的 run() 方法
 *
 * 辅助方法说明：
 *   - getPair(rank): 获取与指定 rank 通信的 Pair
 *   - getLeftPair(): 获取环形拓扑中的左邻居 Pair
 *   - getRightPair(): 获取环形拓扑中的右邻居 Pair
 *
 * 环形拓扑 (Ring Topology):
 *   对于 size=4, rank=2:
 *     左邻居 = (2-1+4) % 4 = 1
 *     右邻居 = (2+1) % 4 = 3
 *
 *   rank 0 → rank 1 → rank 2 → rank 3 → rank 0 (循环)
 *
 * Slot 使用：
 *   每个算法实例在构造时从 Context 分配 slot，
 *   确保并发执行的多个算法实例不会互相干扰。
 */

#pragma once

#include <memory>

#include "context.h"

namespace mini_gloo {

/**
 * @class Algorithm
 * @brief 集体通信算法的抽象基类
 *
 * 子类需要实现 run() 方法来定义具体的集体通信逻辑。
 *
 * 注意：在 Gloo 的演进中，新 API（如 AllreduceOptions）
 * 不再直接继承此类，而是使用函数式接口。
 * 但旧 API 中的算法类（如 AllreduceRing<T>）仍然基于此。
 * 本简化版保留了基于继承的设计以便于理解。
 */
class Algorithm {
 public:
  /**
   * @brief 构造算法实例
   * @param context 集体通信上下文（提供 rank、size、Pair 访问）
   *
   * 构造时自动从 Context 分配一个 slot 用于此算法的通信。
   */
  explicit Algorithm(std::shared_ptr<Context> context)
      : context_(context),
        rank_(context->getRank()),
        size_(context->getSize()),
        slot_(context->nextSlot()) {}

  virtual ~Algorithm() = default;

  /// 执行集体通信操作（子类实现）
  virtual void run() = 0;

 protected:
  /// 获取与指定 rank 的通信 Pair
  std::shared_ptr<transport::Pair> getPair(int rank) {
    return context_->getPair(rank);
  }

  /**
   * @brief 获取环形拓扑中的左邻居 Pair
   *
   * 在环形算法中，数据从左邻居流入当前 rank。
   * left = (rank - 1 + size) % size
   */
  std::shared_ptr<transport::Pair> getLeftPair() {
    int left = (rank_ - 1 + size_) % size_;
    return getPair(left);
  }

  /**
   * @brief 获取环形拓扑中的右邻居 Pair
   *
   * 在环形算法中，数据从当前 rank 流向右邻居。
   * right = (rank + 1) % size
   */
  std::shared_ptr<transport::Pair> getRightPair() {
    int right = (rank_ + 1) % size_;
    return getPair(right);
  }

  std::shared_ptr<Context> context_;  ///< 所属上下文
  int rank_;   ///< 当前 rank（缓存，避免重复访问 context）
  int size_;   ///< 组大小（缓存）
  int slot_;   ///< 此算法实例使用的通信 slot
};

}  // namespace mini_gloo
