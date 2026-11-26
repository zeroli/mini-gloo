#include "mini_gloo/transport/tcp/pair.h"

#include <cstring>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/context.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/helpers.h"
#include "mini_gloo/transport/tcp/unbound_buffer.h"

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
  recvThread_ = std::thread(&Pair::recvLoop, this);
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

void Pair::send(::mini_gloo::transport::UnboundBuffer* tbuf, uint64_t slot,
                size_t offset, size_t nbytes) {
  auto* buf = static_cast<UnboundBuffer*>(tbuf);
  const WireHeader header{slot, static_cast<uint64_t>(nbytes)};
  const char* data = static_cast<const char*>(buf->ptr) + offset;
  try {
    std::lock_guard<std::mutex> lock(writeMutex_);
    if (state_ != State::kConnected || writeClosed_) {
      MG_THROW_IO_EXCEPTION("Pair with rank ", rank_, " is not connected");
    }
    if (nbytes <= kCoalesceThreshold) {
      char tmp[sizeof(WireHeader) + kCoalesceThreshold];
      std::memcpy(tmp, &header, sizeof(header));
      if (nbytes > 0) {
        std::memcpy(tmp + sizeof(header), data, nbytes);
      }
      socket_.writeAll(tmp, sizeof(header) + nbytes);
    } else {
      socket_.writeAll(&header, sizeof(header));
      socket_.writeAll(data, nbytes);
    }
  } catch (const std::exception& e) {
    buf->handleSendError(e.what());
    return;
  }
  // 数据已全部交给内核，用户可以复用这段内存了，因此 send 完成。
  buf->handleSendCompletion(rank_);
}

void Pair::recv(::mini_gloo::transport::UnboundBuffer* tbuf, uint64_t slot,
                size_t offset, size_t nbytes) {
  context_->recvFromAny(static_cast<UnboundBuffer*>(tbuf), slot, offset, nbytes,
                        {rank_});
}

void Pair::readPayload(void* ptr, size_t n) {
  if (n > 0 && !socket_.readAll(ptr, n)) {
    MG_THROW_IO_EXCEPTION("Connection to rank ", rank_, " closed mid-message");
  }
}

void Pair::recvLoop() {
  std::string reason = "peer closed connection";
  try {
    for (;;) {
      WireHeader header{};
      if (!socket_.readAll(&header, sizeof(header))) {
        break;  // 对端正常关闭（在消息边界处 EOF）
      }
      const size_t nbytes = static_cast<size_t>(header.nbytes);

      Context::Claim claim;
      if (context_->claimPendingRecv(rank_, header.slot, &claim)) {
        // 快速路径：直接读进用户 buffer。
        if (claim.nbytes != nbytes) {
          claim.buf->handleRecvError(
              MakeString("Message size mismatch from rank ", rank_,
                         ": expected ", claim.nbytes, " bytes, got ", nbytes),
              true);
          std::vector<char> discard(nbytes);
          readPayload(discard.data(), nbytes);
          continue;
        }
        try {
          readPayload(static_cast<char*>(claim.buf->ptr) + claim.offset, nbytes);
        } catch (const std::exception& e) {
          claim.buf->handleRecvError(e.what(), true);
          throw;
        }
        claim.buf->handleRecvCompletion(rank_, true);
      } else {
        // 慢速路径：还没有匹配的 recv，先读到临时内存。
        std::vector<char> data(nbytes);
        readPayload(data.data(), nbytes);
        context_->deliverOrQueue(rank_, header.slot, std::move(data));
      }
    }
  } catch (const std::exception& e) {
    reason = e.what();
  }

  context_->handlePairClosed(rank_, reason);
  {
    std::lock_guard<std::mutex> lock(recvDoneMutex_);
    recvDone_ = true;
  }
  recvDoneCv_.notify_all();
}

void Pair::closeWrite() {
  std::lock_guard<std::mutex> lock(writeMutex_);
  if (writeClosed_) {
    return;
  }
  writeClosed_ = true;
  if (state_ == State::kConnected) {
    // 发送 FIN。TCP 保证在此之前写入的数据都会先于 FIN 到达对端。
    socket_.shutdownWrite();
  }
}

void Pair::close() {
  closeWrite();

  std::lock_guard<std::mutex> lock(m_);
  if (state_ == State::kClosed) {
    return;
  }
  state_ = State::kClosed;

  if (recvThread_.joinable()) {
    // 优雅关闭：等对端也发来 FIN（接收线程读到 EOF 后退出）。
    // 这样关闭 socket 时接收缓冲区里没有未读数据，不会触发 RST
    // （RST 可能导致我们刚发出、对端还没读走的数据被丢弃）。
    const auto linger = timeout_ > std::chrono::milliseconds(0)
        ? timeout_
        : std::chrono::milliseconds(std::chrono::seconds(30));
    std::unique_lock<std::mutex> doneLock(recvDoneMutex_);
    if (!recvDoneCv_.wait_for(doneLock, linger, [&] { return recvDone_; })) {
      MG_WARN("rank ", context_->rank, ": timed out waiting for rank ", rank_,
              " to close the connection; forcing shutdown");
      socket_.shutdownBoth();
    }
    doneLock.unlock();
    recvThread_.join();
  }
  socket_.close();
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
