/**
 * @file transport.h
 * @brief 传输层抽象接口定义
 *
 * 传输层是 Gloo 的最底层抽象，定义了进程间通信的接口。
 * 设计理念：将"如何通信"与"通信什么"完全解耦。
 *
 * 层次结构:
 *   Device (设备/工厂) → Context (连接管理) → Pair (点对点通道)
 *
 * 在真实 Gloo 中:
 *   - Device 对应一个网络接口（如 eth0、mlx5_0）
 *   - Context 对应一组进程间的连接集合
 *   - Pair 对应两个特定 rank 之间的双向通道
 *   - Buffer 对应注册的 DMA 内存区域（用于零拷贝/RDMA）
 *
 * 在简化版中:
 *   - 使用进程内共享队列模拟网络通信
 *   - 支持多线程环境下的安全收发
 */

#pragma once

#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace mini_gloo {
namespace transport {

/**
 * @class Address
 * @brief 传输地址的抽象表示
 *
 * 在真实网络中，这可能是 IP:Port、IB GID+QPN 等。
 * 这里简化为一个字符串标识。
 */
struct Address {
  std::string data;

  Address() = default;
  explicit Address(const std::string& addr) : data(addr) {}

  /// 序列化为字节（用于通过 Store 交换）
  std::vector<char> serialize() const {
    return std::vector<char>(data.begin(), data.end());
  }

  /// 从字节反序列化
  static Address deserialize(const std::vector<char>& bytes) {
    Address addr;
    addr.data = std::string(bytes.begin(), bytes.end());
    return addr;
  }
};

/**
 * @class Pair
 * @brief 两个 rank 之间的双向通信通道（抽象接口）
 *
 * Pair 是传输层的核心：它代表了两个进程之间建立的连接。
 * 所有集体算法最终通过 Pair 的 send/recv 来交换数据。
 *
 * 关键设计：
 * - slot 参数：标识不同的逻辑通道，允许同一 Pair 上并发多个操作
 * - 阻塞语义：send/recv 在数据完全传输前阻塞（简化版）
 *
 * 在真实 Gloo 中还支持：
 * - 非阻塞操作 + 完成通知
 * - RDMA put/get（单边操作）
 * - UnboundBuffer（任意源接收）
 */
class Pair {
 public:
  virtual ~Pair() = default;

  /// 获取本端地址（用于告知对端如何连接到我）
  virtual Address getAddress() const = 0;

  /// 连接到远端地址（建立实际的通信链路）
  virtual void connect(const Address& remoteAddr) = 0;

  /**
   * @brief 发送数据到对端
   * @param data 待发送数据的指针
   * @param size 数据大小（字节）
   * @param slot 逻辑通道编号（用于区分不同的并发操作）
   *
   * 阻塞直到数据被对端接收。
   */
  virtual void send(const void* data, size_t size, int slot = 0) = 0;

  /**
   * @brief 从对端接收数据
   * @param data 接收缓冲区指针
   * @param size 期望接收的数据大小（字节）
   * @param slot 逻辑通道编号（必须与发送端匹配）
   *
   * 阻塞直到数据到达。
   */
  virtual void recv(void* data, size_t size, int slot = 0) = 0;
};

/**
 * @class Context
 * @brief 传输上下文，管理一个 rank 到所有其他 rank 的 Pair 连接
 *
 * 每个参与集体通信的进程持有一个 transport::Context。
 * 它维护一个 Pair 数组，索引就是远程 rank 编号。
 *
 * Context[rank=0] 的 pairs_[1] 是与 rank 1 通信的 Pair
 * Context[rank=0] 的 pairs_[2] 是与 rank 2 通信的 Pair
 * ...
 */
class Context {
 public:
  virtual ~Context() = default;

  /// 获取指向特定远程 rank 的 Pair
  virtual std::shared_ptr<Pair> getPair(int rank) = 0;

  /// 创建与特定远程 rank 的 Pair（在连接建立阶段调用）
  virtual std::shared_ptr<Pair> createPair(int rank) = 0;

  /// 当前 rank 编号
  int rank;
  /// 集体通信组的总进程数
  int size;
};

/**
 * @class Device
 * @brief 传输设备工厂（抽象接口）
 *
 * Device 是传输层的入口点。每种传输后端（TCP、IB、UV等）
 * 实现自己的 Device 子类。
 *
 * 职责：
 * 1. 创建 transport::Context 实例
 * 2. 管理底层 I/O 资源（线程池、event loop 等）
 * 3. 提供设备描述信息
 *
 * 在真实 Gloo 中，Device 通常是全局单例或少量实例。
 */
class Device {
 public:
  virtual ~Device() = default;

  /// 创建传输上下文（为特定的 rank/size 配置）
  virtual std::shared_ptr<Context> createContext(int rank, int size) = 0;

  /// 设备描述（用于日志/调试）
  virtual std::string str() const = 0;
};

}  // namespace transport
}  // namespace mini_gloo
