/**
 * @file tcp_transport.h
 * @brief 基于进程内共享队列的模拟 TCP 传输实现
 *
 * 在真实 Gloo 的 TCP 传输中：
 * - Device 绑定到一个网络接口，启动 I/O 线程
 * - Pair 使用 TCP socket 建立连接
 * - Buffer 通过 socket 收发数据
 * - 使用 epoll/kqueue 多路复用
 *
 * 在本简化实现中：
 * - 使用进程内共享内存队列（mutex + condition_variable）模拟网络
 * - 每个 Pair 有一个双向消息队列
 * - 无需实际的 socket 连接
 * - 适合单进程多线程测试环境
 *
 * 这种设计让我们可以在单个进程中启动多个"虚拟 rank"，
 * 用多线程模拟分布式环境，便于理解和调试算法逻辑。
 */

#pragma once

#include <condition_variable>
#include <map>
#include <mutex>
#include <queue>
#include <sstream>
#include <string>
#include <vector>

#include "transport.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

/**
 * @class MessageQueue
 * @brief 线程安全的消息队列，模拟网络通信
 *
 * 每个逻辑通道（slot）有独立的队列。
 * 发送方将数据放入队列，接收方从队列取出。
 * 使用 condition_variable 实现阻塞等待。
 */
class MessageQueue {
 public:
  /// 消息结构：包含数据和 slot 标识
  struct Message {
    std::vector<char> data;
    int slot;
  };

  /**
   * @brief 发送消息（将数据放入指定 slot 的队列）
   *
   * 非阻塞：放入后立即返回。
   * 通知等待该 slot 的接收方。
   */
  void push(const void* data, size_t size, int slot) {
    std::lock_guard<std::mutex> lock(mutex_);
    Message msg;
    msg.data.resize(size);
    std::memcpy(msg.data.data(), data, size);
    msg.slot = slot;
    queues_[slot].push(std::move(msg));
    cv_.notify_all();
  }

  /**
   * @brief 接收消息（从指定 slot 的队列取出数据）
   *
   * 阻塞：如果队列为空，等待直到有数据到达。
   * 只匹配指定 slot 的消息，不会误收其他 slot 的数据。
   */
  void pop(void* data, size_t size, int slot) {
    std::unique_lock<std::mutex> lock(mutex_);
    // 等待条件：指定 slot 的队列非空
    cv_.wait(lock, [&]() { return !queues_[slot].empty(); });
    Message& msg = queues_[slot].front();
    // 安全检查：接收的数据大小应匹配
    size_t copySize = std::min(size, msg.data.size());
    std::memcpy(data, msg.data.data(), copySize);
    queues_[slot].pop();
  }

 private:
  std::mutex mutex_;
  std::condition_variable cv_;
  /// 每个 slot 一个独立的 FIFO 队列
  std::map<int, std::queue<Message>> queues_;
};

/**
 * @class ChannelRegistry
 * @brief 全局通道注册表（单例）
 *
 * 管理所有 rank 对之间的消息队列。
 * 使用 "srcRank->dstRank" 格式的 key 索引。
 *
 * 这是模拟传输的核心基础设施：
 * - rank A 发送给 rank B 的数据 → queues_["A->B"]
 * - rank B 从 rank A 接收数据 → queues_["A->B"]
 *
 * 在真实网络中，这个角色由 TCP 连接或 IB Queue Pair 承担。
 */
class ChannelRegistry {
 public:
  static ChannelRegistry& instance() {
    static ChannelRegistry reg;
    return reg;
  }

  /// 获取从 src 到 dst 的消息队列（懒创建）
  std::shared_ptr<MessageQueue> getQueue(int src, int dst) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string key = std::to_string(src) + "->" + std::to_string(dst);
    if (queues_.find(key) == queues_.end()) {
      queues_[key] = std::make_shared<MessageQueue>();
    }
    return queues_[key];
  }

  /// 清空所有队列（用于测试间的状态重置）
  void reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    queues_.clear();
  }

 private:
  ChannelRegistry() = default;
  std::mutex mutex_;
  std::map<std::string, std::shared_ptr<MessageQueue>> queues_;
};

/**
 * @class TcpPair
 * @brief 模拟 TCP Pair 实现
 *
 * 通过 ChannelRegistry 中的共享队列与远端通信。
 * send() 将数据放入 "localRank->remoteRank" 队列
 * recv() 从 "remoteRank->localRank" 队列取出数据
 */
class TcpPair : public Pair {
 public:
  TcpPair(int localRank, int remoteRank)
      : localRank_(localRank), remoteRank_(remoteRank) {
    // 获取双向队列引用
    sendQueue_ = ChannelRegistry::instance().getQueue(localRank, remoteRank);
    recvQueue_ = ChannelRegistry::instance().getQueue(remoteRank, localRank);
  }

  Address getAddress() const override {
    // 地址就是 rank 编号的字符串表示
    return Address(std::to_string(localRank_));
  }

  void connect(const Address& /*remoteAddr*/) override {
    // 在模拟传输中，连接是隐式的（共享队列已存在）
    // 真实实现中这里会建立 TCP 连接
    connected_ = true;
  }

  void send(const void* data, size_t size, int slot = 0) override {
    sendQueue_->push(data, size, slot);
  }

  void recv(void* data, size_t size, int slot = 0) override {
    recvQueue_->pop(data, size, slot);
  }

 private:
  int localRank_;
  int remoteRank_;
  bool connected_ = false;
  std::shared_ptr<MessageQueue> sendQueue_;
  std::shared_ptr<MessageQueue> recvQueue_;
};

/**
 * @class TcpContext
 * @brief 模拟 TCP 传输上下文
 *
 * 管理当前 rank 到所有其他 rank 的 TcpPair。
 * pairs_ 按远程 rank 索引。
 */
class TcpContext : public Context {
 public:
  TcpContext(int rank, int size) {
    this->rank = rank;
    this->size = size;
    pairs_.resize(size);
  }

  std::shared_ptr<Pair> createPair(int remoteRank) override {
    auto pair = std::make_shared<TcpPair>(rank, remoteRank);
    pairs_[remoteRank] = pair;
    return pair;
  }

  std::shared_ptr<Pair> getPair(int remoteRank) override {
    return pairs_[remoteRank];
  }

 private:
  std::vector<std::shared_ptr<Pair>> pairs_;
};

/**
 * @class TcpDevice
 * @brief 模拟 TCP 设备工厂
 *
 * 在真实 Gloo 中，TcpDevice 会：
 * - 绑定到指定的网络接口
 * - 启动 I/O 复用线程（epoll loop）
 * - 管理 socket 生命周期
 *
 * 简化版只需创建 TcpContext 即可。
 */
class TcpDevice : public Device {
 public:
  std::shared_ptr<Context> createContext(int rank, int size) override {
    return std::make_shared<TcpContext>(rank, size);
  }

  std::string str() const override { return "TcpDevice(simulated)"; }
};

/// 工厂函数：创建模拟 TCP 设备
inline std::shared_ptr<Device> createDevice() {
  return std::make_shared<TcpDevice>();
}

}  // namespace tcp
}  // namespace transport
}  // namespace mini_gloo
