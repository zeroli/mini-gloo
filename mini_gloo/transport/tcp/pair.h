// 对应 gloo/transport/tcp/pair.h
#pragma once

#include <atomic>
#include <chrono>
#include <mutex>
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

  void close() override;

  // 对端 rank。
  int remoteRank() const {
    return rank_;
  }

 protected:
  // 连接建立后双方互换 rank 进行校验，防止序列号路由出错时把数据发给错误的对端。
  void exchangeRanks();

  // 用裸指针引用父对象：Context 通过 unique_ptr 持有 Pair，生命周期一定更长。
  Context* const context_;
  Device* const device_;
  const int rank_;
  const std::chrono::milliseconds timeout_;

  Address self_;
  Address peer_;
  Socket socket_;

  std::mutex m_;
  std::atomic<State> state_{State::kInitializing};
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
