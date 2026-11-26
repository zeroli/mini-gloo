// 对应 gloo/transport/tcp/pair.h
//
// 线程模型（与 gloo 不同，见 docs/step05-data-path.md）：
//   - 发送：调用者线程持有 writeMutex_，同步把“消息头 + 负载”写进 socket。
//   - 接收：每个 Pair 一个后台线程 recvLoop()，不停地读“消息头 + 负载”，
//           交给 Context 做匹配。
//
// 线路格式（每条消息）：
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

  Pair(Context* context, Device* device, int rank,
       std::chrono::milliseconds timeout);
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

  void recv(::mini_gloo::transport::UnboundBuffer* buf, uint64_t slot,
            size_t offset, size_t nbytes) override;

  // 关闭第一阶段：半关闭写方向（发送 FIN）。之后不能再发送。
  void closeWrite();

  // 关闭第二阶段：等待对端也关闭（接收线程读到 EOF），然后释放 socket。
  void close() override;

  int remoteRank() const {
    return rank_;
  }

 protected:
  struct WireHeader {
    uint64_t slot;
    uint64_t nbytes;
  };

  // 不超过该大小的消息，把头和负载拼在一起只调用一次 send。
  static constexpr size_t kCoalesceThreshold = 4096;

  void exchangeRanks();

  void recvLoop();

  // 读满 n 字节，EOF 也视为错误（消息被截断）。
  void readPayload(void* ptr, size_t n);

  Context* const context_;
  Device* const device_;
  const int rank_;
  const std::chrono::milliseconds timeout_;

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
