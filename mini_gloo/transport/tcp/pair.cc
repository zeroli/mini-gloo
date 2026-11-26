#include "mini_gloo/transport/tcp/pair.h"

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/context.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/helpers.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

Pair::Pair(Context* context, Device* device, int rank,
           std::chrono::milliseconds timeout)
    : context_(context),
      device_(device),
      rank_(rank),
      timeout_(timeout),
      self_(device->nextAddress()) {}

Pair::~Pair() {
  close();
}

void Pair::connect(const std::vector<char>& bytes) {
  std::lock_guard<std::mutex> lock(m_);
  MG_ENFORCE(state_ == State::kInitializing, "Pair already connected/closed");
  peer_ = Address(bytes);

  socket_ = device_->connect(self_, peer_, timeout_);
  socket_.setNoDelay(true);
  // 握手阶段设置接收超时，防止对端异常时永久阻塞；握手完成后恢复为不超时。
  socket_.setRecvTimeout(timeout_);
  exchangeRanks();
  socket_.setRecvTimeout(std::chrono::milliseconds(0));

  state_ = State::kConnected;
  MG_DEBUG("rank ", context_->rank, " connected to rank ", rank_, " (",
           self_.str(), " <-> ", peer_.str(), ")");
}

void Pair::exchangeRanks() {
  // 双方都是“先写后读”。8 字节一定能放进内核发送缓冲区，不会死锁。
  writeUint64(socket_, static_cast<uint64_t>(context_->rank));
  uint64_t remote = 0;
  if (!readUint64(socket_, remote)) {
    MG_THROW_IO_EXCEPTION("Connection closed during handshake with rank ", rank_);
  }
  MG_ENFORCE_EQ(static_cast<int>(remote), rank_,
                "Connected to unexpected rank (sequence number mismatch?)");
}

bool Pair::isConnected() {
  return state_ == State::kConnected;
}

void Pair::close() {
  std::lock_guard<std::mutex> lock(m_);
  if (state_ == State::kClosed) {
    return;
  }
  state_ = State::kClosed;
  if (socket_.valid()) {
    socket_.shutdownBoth();
    socket_.close();
  }
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
