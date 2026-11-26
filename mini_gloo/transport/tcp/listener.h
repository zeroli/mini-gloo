// 对应 gloo/transport/tcp/listener.h
//
// Listener 持有 Device 唯一的监听 socket，并在后台线程中 accept 新连接。
//
// 每条新连接建立后，主动方会先写入 8 字节的序列号（seq），
// 表明它想连接的是本端哪一个 Pair。Listener 读出 seq 后把连接放进
// “已到达连接表”，等待对应的 Pair 调用 waitForConnection(seq) 领取。
//
//   主动方                         被动方 Listener                被动方 Pair(seq=3)
//   connect() ───────────────────> accept()
//   write(seq=3) ────────────────> read seq=3 → connected_[3]
//                                                   <───────── waitForConnection(3)
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

#include "mini_gloo/transport/tcp/address.h"
#include "mini_gloo/transport/tcp/socket.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

class Listener {
 public:
  explicit Listener(const Address& bindAddress);
  ~Listener();

  Listener(const Listener&) = delete;
  Listener& operator=(const Listener&) = delete;

  // 监听地址（seq 未设置）。
  const Address& address() const {
    return address_;
  }

  // 分配一个新的序列号，并返回带该序列号的地址（用作某个 Pair 的地址）。
  Address nextAddress();

  // 阻塞等待序列号为 seq 的连接到达；超时抛 IoException。
  Socket waitForConnection(sequence_number_t seq, std::chrono::milliseconds timeout);

 private:
  void acceptLoop();

  Socket listener_;
  Address address_;
  std::atomic<sequence_number_t> nextSeq_{0};

  std::mutex m_;
  std::condition_variable cv_;
  std::map<sequence_number_t, Socket> connected_;

  std::atomic<bool> done_{false};
  std::thread thread_;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
