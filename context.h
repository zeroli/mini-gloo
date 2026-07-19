/**
 * @file context.h
 * @brief Gloo 上下文 — 集体通信的核心控制结构
 *
 * Context 是整个 Gloo 库的中心对象，类似于 MPI 中的 Communicator。
 * 它封装了：
 *   1. 当前进程的身份信息（rank, size）
 *   2. 传输层基础设施（transport::Context，持有所有 Pair）
 *   3. Slot 分配器（为并发操作分配唯一标识）
 *
 * 生命周期：
 *   1. 创建 Context，指定 rank 和 size
 *   2. 调用 connectFullMesh() 建立全连接
 *   3. 将 Context 传入各集体算法使用
 *   4. 析构时关闭所有连接
 *
 * 在真实 Gloo 中，Context 还支持：
 *   - 超时配置
 *   - 多 transport 设备
 *   - 异步操作追踪
 */

#pragma once

#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "store.h"
#include "transport/transport.h"

namespace mini_gloo {

/**
 * @class Context
 * @brief 集体通信上下文
 *
 * 使用示例：
 * @code
 *   auto device = transport::tcp::createDevice();
 *   auto ctx = std::make_shared<Context>(rank, size);
 *   ctx->connectFullMesh(store, device);
 *   // 现在可以用 ctx 执行集体操作了
 * @endcode
 */
class Context {
 public:
  /**
   * @brief 构造上下文
   * @param rank 当前进程在组中的编号 [0, size)
   * @param size 组中的总进程数
   */
  Context(int rank, int size) : rank_(rank), size_(size), nextSlot_(0) {}

  /**
   * @brief 通过 Store 建立全连接拓扑（Full Mesh）
   *
   * 这是 Gloo 的 Rendezvous 过程：
   *
   * 步骤1: 创建传输上下文和所有 Pair
   *   对于 size=4 的情况，rank 0 会创建 Pair[1], Pair[2], Pair[3]
   *
   * 步骤2: 将自己的所有 Pair 地址发布到 Store
   *   key: "rank/{myRank}/addr/{remoteRank}"
   *   value: 该 Pair 的本地端地址（序列化字节）
   *
   * 步骤3: 等待所有对端的地址出现在 Store 中
   *
   * 步骤4: 用对端地址连接所有 Pair
   *   pair[i].connect(addressOf(rank i's pair for me))
   *
   * 最终所有 rank 两两之间都有双向连接。
   *
   * @param store 用于交换地址的共享存储
   * @param device 传输设备（工厂，用于创建传输上下文）
   */
  void connectFullMesh(rendezvous::Store& store,
                       std::shared_ptr<transport::Device> device) {
    // 步骤 1: 创建传输上下文
    transportContext_ = device->createContext(rank_, size_);

    // 步骤 2: 为每个远程 rank 创建 Pair，并发布地址
    for (int i = 0; i < size_; i++) {
      if (i == rank_) continue;  // 不需要与自己建立连接

      auto pair = transportContext_->createPair(i);
      auto addr = pair->getAddress();

      // 将本 Pair 的地址发布到 Store
      // key 格式: "rank/{myRank}/addr/{remoteRank}"
      std::string key =
          "rank/" + std::to_string(rank_) + "/addr/" + std::to_string(i);
      store.set(key, addr.serialize());
    }

    // 步骤 3: 等待所有对端的地址就绪
    std::vector<std::string> waitKeys;
    for (int i = 0; i < size_; i++) {
      if (i == rank_) continue;
      // 等待 rank i 为我发布的地址
      std::string key =
          "rank/" + std::to_string(i) + "/addr/" + std::to_string(rank_);
      waitKeys.push_back(key);
    }
    store.wait(waitKeys);

    // 步骤 4: 用对端地址连接所有 Pair
    for (int i = 0; i < size_; i++) {
      if (i == rank_) continue;
      std::string key =
          "rank/" + std::to_string(i) + "/addr/" + std::to_string(rank_);
      auto addrBytes = store.get(key);
      auto remoteAddr = transport::Address::deserialize(addrBytes);
      transportContext_->getPair(i)->connect(remoteAddr);
    }
  }

  /// 获取当前 rank
  int getRank() const { return rank_; }

  /// 获取组大小
  int getSize() const { return size_; }

  /**
   * @brief 获取与指定远程 rank 的 Pair
   *
   * 集体算法通过此方法获取通信通道。
   * 例如 Ring 算法只获取左右邻居的 Pair。
   */
  std::shared_ptr<transport::Pair> getPair(int rank) {
    return transportContext_->getPair(rank);
  }

  /**
   * @brief 分配下一个可用的 slot 编号
   *
   * Slot 机制说明：
   * - 当多个集体操作并发执行时，它们的消息可能交叉
   * - 每个操作使用不同的 slot，确保消息不会被错误接收
   * - 类似于 MPI 中的 tag 概念
   *
   * 例如：同时执行 allreduce 和 barrier，
   * allreduce 使用 slot 0，barrier 使用 slot 1，
   * 两者的消息不会互相干扰。
   *
   * @return 唯一的 slot 编号
   */
  int nextSlot() { return nextSlot_++; }

 private:
  int rank_;   ///< 当前 rank 编号
  int size_;   ///< 组内总进程数
  int nextSlot_;  ///< 下一个可用 slot

  /// 传输层上下文（持有所有 Pair 连接）
  std::shared_ptr<transport::Context> transportContext_;
};

}  // namespace mini_gloo
