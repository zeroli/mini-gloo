// 对应 gloo/transport/tcp/unbound_buffer.h
//
// 完成事件模型：
//   - 每完成一个 recv，recvCompletions_ 加一并记录来源 rank；waitRecv 消费一个。
//   - send 同理。
//   - 出错时记录异常，之后所有 wait 都会抛出该异常。
//
// 锁顺序：Context::mutex_ → UnboundBuffer::m_。本类不会在持有 m_ 时去获取 Context 的锁。
#pragma once

#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <string>

#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

class Context;

class UnboundBuffer : public ::mini_gloo::transport::UnboundBuffer {
 public:
  UnboundBuffer(const std::shared_ptr<Context>& context, void* ptr, size_t size);
  ~UnboundBuffer() override;

  bool waitRecv(int* rank, std::chrono::milliseconds timeout) override;
  bool waitSend(int* rank, std::chrono::milliseconds timeout) override;

  void abortWaitRecv() override;
  void abortWaitSend() override;

  void send(int dstRank, uint64_t slot, size_t offset, size_t nbytes) override;

  void recv(int srcRank, uint64_t slot, size_t offset, size_t nbytes) override;

  void recv(std::vector<int> srcRanks, uint64_t slot, size_t offset,
            size_t nbytes) override;

  // ---- 以下由传输层内部（Context / Pair）调用 ----

  // 接收线程开始直接往本 buffer 写数据之前调用（调用者持有 Context 锁）。
  // 析构函数会等待所有进行中的写入结束，避免写入已释放的内存。
  void beginInflightRecv();

  // 一个 recv 完成。inflight 表示是否对应之前的 beginInflightRecv。
  void handleRecvCompletion(int rank, bool inflight);

  // recv 出错（对端断开、大小不匹配等）。
  void handleRecvError(const std::string& msg, bool inflight);

  void handleSendCompletion(int rank);

  void handleSendError(const std::string& msg);

 private:
  // 把 kUnsetTimeout 解析成 Context 的默认超时。
  std::chrono::milliseconds resolveTimeout(std::chrono::milliseconds timeout) const;

  // 检查 [offset, offset+nbytes) 合法，并解析 kUnspecifiedByteCount。
  size_t resolveByteCount(size_t offset, size_t nbytes) const;

  // waitRecv/waitSend 的共同实现。
  bool waitFor(
      const char* what,
      int* rank,
      std::chrono::milliseconds timeout,
      std::deque<int>& completions,
      bool& abortFlag,
      std::exception_ptr& error);

  std::shared_ptr<Context> context_;

  std::mutex m_;
  std::condition_variable cv_;

  std::deque<int> recvCompletions_;
  std::deque<int> sendCompletions_;
  bool abortRecv_ = false;
  bool abortSend_ = false;
  std::exception_ptr recvError_;
  std::exception_ptr sendError_;
  int inflightRecvs_ = 0;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
