#include "mini_gloo/transport/tcp/unbound_buffer.h"

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/context.h"
#include "mini_gloo/transport/tcp/pair.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

UnboundBuffer::UnboundBuffer(
    const std::shared_ptr<Context>& context, void* ptr, size_t size)
    : ::mini_gloo::transport::UnboundBuffer(ptr, size), context_(context) {}

UnboundBuffer::~UnboundBuffer() {
  // 1. 从 Matcher 中撤销还没被匹配的 recv，之后接收线程不会再选中本 buffer；
  // 2. 等待已经被选中、正在写入本 buffer 的接收操作完成。
  context_->matcher().cancelPendingRecvs(this);
  std::unique_lock<std::mutex> lock(m_);
  cv_.wait(lock, [&] { return inflightRecvs_ == 0; });
}

std::chrono::milliseconds UnboundBuffer::resolveTimeout(
    std::chrono::milliseconds timeout) const {
  return timeout == kUnsetTimeout ? context_->getTimeout() : timeout;
}

size_t UnboundBuffer::resolveByteCount(size_t offset, size_t nbytes) const {
  MG_ENFORCE_LE(offset, size, "offset out of range");
  if (nbytes == kUnspecifiedByteCount) {
    nbytes = size - offset;
  }
  MG_ENFORCE_LE(nbytes, size - offset, "byte count out of range");
  return nbytes;
}

bool UnboundBuffer::waitFor(
    const char* what,
    int* rank,
    std::chrono::milliseconds timeout,
    std::deque<int>& completions,
    bool& abortFlag,
    std::exception_ptr& error) {
  timeout = resolveTimeout(timeout);
  std::unique_lock<std::mutex> lock(m_);
  auto ready = [&] { return !completions.empty() || abortFlag || error; };
  if (timeout == kNoTimeout) {
    cv_.wait(lock, ready);
  } else if (!cv_.wait_for(lock, timeout, ready)) {
    MG_THROW_IO_EXCEPTION("Timed out waiting ", timeout.count(), "ms for ",
                          what, " operation to complete");
  }
  // 优先返回已经完成的操作，其次才报告错误或中止。
  if (!completions.empty()) {
    if (rank != nullptr) {
      *rank = completions.front();
    }
    completions.pop_front();
    return true;
  }
  if (error) {
    std::rethrow_exception(error);
  }
  abortFlag = false;
  return false;
}

bool UnboundBuffer::waitRecv(int* rank, std::chrono::milliseconds timeout) {
  return waitFor("recv", rank, timeout, recvCompletions_, abortRecv_, recvError_);
}

bool UnboundBuffer::waitSend(int* rank, std::chrono::milliseconds timeout) {
  return waitFor("send", rank, timeout, sendCompletions_, abortSend_, sendError_);
}

void UnboundBuffer::abortWaitRecv() {
  {
    std::lock_guard<std::mutex> lock(m_);
    abortRecv_ = true;
  }
  cv_.notify_all();
}

void UnboundBuffer::abortWaitSend() {
  {
    std::lock_guard<std::mutex> lock(m_);
    abortSend_ = true;
  }
  cv_.notify_all();
}

void UnboundBuffer::send(int dstRank, uint64_t slot, size_t offset, size_t nbytes) {
  nbytes = resolveByteCount(offset, nbytes);
  MG_ENFORCE_NE(dstRank, context_->rank, "Cannot send to self");
  auto& pair = context_->getPair(dstRank);
  MG_ENFORCE(pair, "No pair for rank ", dstRank);
  pair->send(this, slot, offset, nbytes);
}

void UnboundBuffer::recv(int srcRank, uint64_t slot, size_t offset, size_t nbytes) {
  recv(std::vector<int>{srcRank}, slot, offset, nbytes);
}

void UnboundBuffer::recv(std::vector<int> srcRanks, uint64_t slot,
                         size_t offset, size_t nbytes) {
  nbytes = resolveByteCount(offset, nbytes);
  MG_ENFORCE(!srcRanks.empty(), "Need at least one source rank");
  for (int r : srcRanks) {
    MG_ENFORCE(r >= 0 && r < context_->size, "Invalid source rank ", r);
    MG_ENFORCE_NE(r, context_->rank, "Cannot recv from self");
  }
  context_->matcher().recvFromAny(this, slot, offset, nbytes, srcRanks);
}

void UnboundBuffer::beginInflightRecv() {
  std::lock_guard<std::mutex> lock(m_);
  inflightRecvs_++;
}

// 以下 handle* 函数都在【持有 m_ 时】调用 notify_all。
//
// 如果先释放锁再 notify：析构函数可能在这两步之间被唤醒（虚假唤醒或其它 notify），
// 看到 inflightRecvs_ == 0 后返回，对象被销毁，随后这里对已销毁的 cv_ 调用 notify_all
// —— 未定义行为。持锁 notify 保证析构函数在本函数返回之前无法重新拿到锁。
void UnboundBuffer::handleRecvCompletion(int rank, bool inflight) {
  std::lock_guard<std::mutex> lock(m_);
  recvCompletions_.push_back(rank);
  if (inflight) {
    inflightRecvs_--;
  }
  cv_.notify_all();
}

void UnboundBuffer::handleRecvError(const std::string& msg, bool inflight) {
  std::lock_guard<std::mutex> lock(m_);
  if (!recvError_) {
    recvError_ = std::make_exception_ptr(IoException(msg));
  }
  if (inflight) {
    inflightRecvs_--;
  }
  cv_.notify_all();
}

void UnboundBuffer::handleSendCompletion(int rank) {
  std::lock_guard<std::mutex> lock(m_);
  sendCompletions_.push_back(rank);
  cv_.notify_all();
}

void UnboundBuffer::handleSendError(const std::string& msg) {
  std::lock_guard<std::mutex> lock(m_);
  if (!sendError_) {
    sendError_ = std::make_exception_ptr(IoException(msg));
  }
  cv_.notify_all();
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
