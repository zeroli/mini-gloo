// 对应 gloo/transport/pair.h
//
// Pair 表示本进程与某一个远端 rank 之间的点对点连接。
// 一个大小为 N 的通信组里，每个进程持有 N-1 个 Pair。
#pragma once

#include <cstdint>
#include <vector>

#include "mini_gloo/transport/address.h"

namespace mini_gloo {
namespace transport {

class UnboundBuffer;

class Pair {
 public:
  virtual ~Pair() = default;

  // 本端地址。在调用 connect 之前就已确定，用来发布到 Store 中。
  virtual const Address& address() const = 0;

  // 用对端地址（序列化字节）建立连接，阻塞直到连接建立或超时。
  virtual void connect(const std::vector<char>& bytes) = 0;

  virtual bool isConnected() = 0;

  virtual void close() = 0;

  // 把 buf 的 [offset, offset+nbytes) 发送给对端，消息带 slot 标签。
  virtual void send(UnboundBuffer* buf, uint64_t slot, size_t offset,
                    size_t nbytes) = 0;

  // 从对端接收一条 slot 标签的消息到 buf 的 [offset, offset+nbytes)。
  virtual void recv(UnboundBuffer* buf, uint64_t slot, size_t offset,
                    size_t nbytes) = 0;
};

} // namespace transport
} // namespace mini_gloo
