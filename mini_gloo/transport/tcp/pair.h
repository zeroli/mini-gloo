// 对应 gloo/transport/tcp/pair.h
//
// 线程模型（与 gloo 不同，见 docs/step05-data-path.md）：
//   - 发送：调用者线程持有 writeMutex_，同步把“消息头 + 负载”写进 socket。
//   - 接收：每个 Pair 一个后台线程 recvLoop()，不停地读“消息头 + 负载”，
//           交给 Context 的 Matcher 做匹配。
//
// 线路格式（每条消息，整数均为大端，与 Address 的序列化保持一致）：
//   +------------------+------------------+---------------------+
//   | slot (uint64)    | nbytes (uint64)  | payload (nbytes)    |
//   +------------------+------------------+---------------------+
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "mini_gloo/transport/pair.h"
#include "mini_gloo/transport/tcp/address.h"
#include "mini_gloo/transport/tcp/socket.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

class Context;
class Device;

class Pair : public ::mini_gloo::transport::Pair {
 public:
  enum class State {
    kInitializing,
    kConnected,
    kClosed,
  };

  Pair(Context* context, Device* device, int rank);
  ~Pair() override;

  Pair(const Pair&) = delete;
  Pair& operator=(const Pair&) = delete;

  const Address& address() const override {
    return self_;
  }

  void connect(const std::vector<char>& bytes) override;

  bool isConnected() override;

  void send(::mini_gloo::transport::UnboundBuffer* buf, uint64_t slot,
            size_t offset, size_t nbytes) override;

  // 关闭第一阶段：半关闭写方向（发送 FIN）。之后不能再发送。
  void closeWrite();

  // 关闭第二阶段：等待对端也关闭（接收线程读到 EOF），然后释放 socket。
  void close() override;

  int remoteRank() const {
    return rank_;
  }

 protected:
  static constexpr size_t kHeaderSize = 16;

  // 不超过该大小的消息，把头和负载拼在一起只调用一次 send。
  static constexpr size_t kCoalesceThreshold = 4096;

  // 超时总是从 Context 读取，Context::setTimeout 之后立即对已有的 Pair 生效。
  std::chrono::milliseconds timeout() const;

  void exchangeRanks(std::chrono::milliseconds timeout);

  void recvLoop();

  // 读满 n 字节，EOF 也视为错误（消息被截断）。
  void readPayload(void* ptr, size_t n);

  // 用裸指针引用父对象：Context 通过 unique_ptr 持有 Pair，生命周期一定更长。
  Context* const context_;
  Device* const device_;
  const int rank_;

  Address self_;
  Address peer_;
  Socket socket_;

  // 保护 state_ 的状态迁移（connect / close）。
  std::mutex m_;
  std::atomic<State> state_{State::kInitializing};

  // 串行化写操作：多个线程可能同时向同一个对端发送。
  std::mutex writeMutex_;
  bool writeClosed_ = false;

  std::thread recvThread_;
  std::mutex recvDoneMutex_;
  std::condition_variable recvDoneCv_;
  bool recvDone_ = false;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
