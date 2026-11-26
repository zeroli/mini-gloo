// 对应 gloo/transport/tcp/socket.h
//
// 对原生 socket 句柄的 RAII 封装。只提供阻塞式 IO：
// gloo 使用非阻塞 socket + epoll 事件循环，mini-gloo 用“每个连接一个接收线程 + 阻塞 IO”，
// 代码更直观，也更容易跨平台（Windows 没有 epoll）。
#pragma once

#include <chrono>
#include <cstddef>

#include "mini_gloo/transport/tcp/address.h"
#include "mini_gloo/transport/tcp/net.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

class Socket {
 public:
  Socket() = default;
  explicit Socket(native_socket_t fd) : fd_(fd) {}
  ~Socket();

  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  Socket(Socket&& other) noexcept;
  Socket& operator=(Socket&& other) noexcept;

  // 创建监听 socket：bind 到 addr（端口为 0 时由系统分配）并 listen。
  static Socket listen(const Address& addr, int backlog = 128);

  // 主动连接 addr，整个过程（包括 TCP 握手本身）不超过 timeout；kNoTimeout 表示不限时。
  // 如果对端还没开始监听（连接被拒绝），在 timeout 内不断重试。
  static Socket connect(const Address& addr, std::chrono::milliseconds timeout);

  // 阻塞等待一个新连接。
  Socket accept();

  // 写完全部 n 字节，失败抛 IoException。
  void writeAll(const void* buf, size_t n);

  // 读满 n 字节。
  // 如果在读到任何字节之前对端正常关闭连接（EOF），返回 false；
  // 读到一半遇到 EOF 或者发生错误，抛 IoException。
  bool readAll(void* buf, size_t n);

  // 关闭 Nagle 算法，小消息立即发送，降低延迟。
  void setNoDelay(bool on);

  // 设置接收超时（SO_RCVTIMEO），0 表示永不超时。超时后 readAll 抛 IoException。
  void setRecvTimeout(std::chrono::milliseconds timeout);

  // 半关闭：不再发送数据，对端 read 会得到 EOF。
  void shutdownWrite();

  // 全关闭：唤醒阻塞在本 socket 上的 recv/accept 调用。
  void shutdownBoth();

  void close();

  bool valid() const {
    return fd_ != kInvalidSocket;
  }

  native_socket_t fd() const {
    return fd_;
  }

  // 本端地址（getsockname）。
  Address sockName() const;

  // 对端地址（getpeername）。
  Address peerName() const;

 private:
  native_socket_t fd_ = kInvalidSocket;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
