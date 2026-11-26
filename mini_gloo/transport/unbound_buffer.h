// 对应 gloo/transport/unbound_buffer.h
//
// UnboundBuffer 代表一块用户内存，可以作为 send 的源或 recv 的目的地。
// “Unbound” 是指它不绑定到某个特定的 Pair：同一个 buffer 可以发给任意 rank、
// 从任意 rank 接收，甚至可以“从一组 rank 中的任意一个”接收（recv-from-any）。
//
// 所有操作都是异步的：send/recv 只是“发起”，需要用 waitSend/waitRecv 等待完成。
// 一个 buffer 上可以同时挂多个操作，每次 wait 消费一个完成事件。
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace mini_gloo {
namespace transport {

// 表示“使用 Context 的默认超时”。
constexpr auto kUnsetTimeout = std::chrono::milliseconds(-1);

class UnboundBuffer {
 public:
  UnboundBuffer(void* ptr, size_t size) : ptr(ptr), size(size) {}
  virtual ~UnboundBuffer() = default;

  void* const ptr;
  const size_t size;

  // 等待一个 recv 完成。rank 非空时写入数据来源的 rank。
  // 返回 true 表示完成，false 表示被 abortWaitRecv 中止。超时或出错抛 IoException。
  virtual bool waitRecv(int* rank, std::chrono::milliseconds timeout) = 0;

  // 等待一个 send 完成，语义同上。
  virtual bool waitSend(int* rank, std::chrono::milliseconds timeout) = 0;

  virtual void abortWaitRecv() = 0;
  virtual void abortWaitSend() = 0;

  bool waitRecv() {
    return waitRecv(nullptr, kUnsetTimeout);
  }
  bool waitSend() {
    return waitSend(nullptr, kUnsetTimeout);
  }
  bool waitRecv(int* rank) {
    return waitRecv(rank, kUnsetTimeout);
  }
  bool waitSend(int* rank) {
    return waitSend(rank, kUnsetTimeout);
  }
  bool waitRecv(std::chrono::milliseconds timeout) {
    return waitRecv(nullptr, timeout);
  }
  bool waitSend(std::chrono::milliseconds timeout) {
    return waitSend(nullptr, timeout);
  }

  // 未指定字节数时，默认是从 offset 到 buffer 末尾。
  static constexpr size_t kUnspecifiedByteCount =
      std::numeric_limits<size_t>::max();

  // 把 [offset, offset+nbytes) 发送给 dstRank，消息打上 slot 标签。
  virtual void send(
      int dstRank,
      uint64_t slot,
      size_t offset = 0,
      size_t nbytes = kUnspecifiedByteCount) = 0;

  // 从 srcRank 接收一条 slot 标签的消息到 [offset, offset+nbytes)。
  virtual void recv(
      int srcRank,
      uint64_t slot,
      size_t offset = 0,
      size_t nbytes = kUnspecifiedByteCount) = 0;

  // recv-from-any：从 srcRanks 中任意一个先到的 rank 接收。
  virtual void recv(
      std::vector<int> srcRanks,
      uint64_t slot,
      size_t offset = 0,
      size_t nbytes = kUnspecifiedByteCount) = 0;
};

} // namespace transport
} // namespace mini_gloo
