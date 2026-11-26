#include "mini_gloo/transport/tcp/context.h"

#include <algorithm>
#include <cstring>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/pair.h"
#include "mini_gloo/transport/tcp/unbound_buffer.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

Context::Context(std::shared_ptr<Device> device, int rank, int size)
    : ::mini_gloo::transport::Context(rank, size),
      device_(std::move(device)),
      unexpected_(size),
      closed_(size, false),
      closeReason_(size) {}

Context::~Context() {
  // 两阶段关闭：先对所有连接发送 FIN，再逐个等待对端的 FIN。
  // 如果逐个“发 FIN + 等 FIN”，可能出现 A 等 B、B 等 C、C 等 A 的循环等待。
  for (auto& pair : pairs_) {
    if (pair) {
      static_cast<Pair*>(pair.get())->closeWrite();
    }
  }
  for (auto& pair : pairs_) {
    if (pair) {
      pair->close();
    }
  }
  pairs_.clear();
}

std::unique_ptr<::mini_gloo::transport::Pair>& Context::createPair(int rank) {
  MG_ENFORCE(rank >= 0 && rank < size, "Invalid rank ", rank);
  MG_ENFORCE_NE(rank, this->rank, "Cannot create pair with self");
  pairs_[rank] = std::make_unique<Pair>(this, device_.get(), rank, getTimeout());
  return pairs_[rank];
}

std::unique_ptr<::mini_gloo::transport::UnboundBuffer>
Context::createUnboundBuffer(void* ptr, size_t size) {
  return std::make_unique<UnboundBuffer>(shared_from_this(), ptr, size);
}

bool Context::allRanksClosed(const std::vector<int>& ranks) const {
  return std::all_of(ranks.begin(), ranks.end(),
                     [&](int r) { return closed_[r]; });
}

void Context::completeWithData(const PendingRecv& recv, int rank,
                               const std::vector<char>& data) {
  if (data.size() != recv.nbytes) {
    recv.buf->handleRecvError(
        MakeString("Message size mismatch from rank ", rank, ": expected ",
                   recv.nbytes, " bytes, got ", data.size()),
        false);
    return;
  }
  if (!data.empty()) {
    std::memcpy(static_cast<char*>(recv.buf->ptr) + recv.offset, data.data(),
                data.size());
  }
  recv.buf->handleRecvCompletion(rank, false);
}

void Context::recvFromAny(UnboundBuffer* buf, uint64_t slot, size_t offset,
                          size_t nbytes, const std::vector<int>& ranks) {
  std::lock_guard<std::mutex> lock(mutex_);
  PendingRecv recv{buf, ranks, offset, nbytes};

  // 在所有候选 rank 的缓存中，找最早到达的那条 slot 消息。
  int bestRank = -1;
  uint64_t bestArrival = 0;
  for (int r : ranks) {
    auto it = unexpected_[r].find(slot);
    if (it == unexpected_[r].end() || it->second.empty()) {
      continue;
    }
    const auto arrival = it->second.front().arrival;
    if (bestRank == -1 || arrival < bestArrival) {
      bestRank = r;
      bestArrival = arrival;
    }
  }

  if (bestRank != -1) {
    auto& queue = unexpected_[bestRank][slot];
    auto message = std::move(queue.front());
    queue.pop_front();
    if (queue.empty()) {
      unexpected_[bestRank].erase(slot);
    }
    completeWithData(recv, bestRank, message.data);
    return;
  }

  if (allRanksClosed(ranks)) {
    buf->handleRecvError(
        MakeString("Connection to rank(s) ", Join(ranks, ","),
                   " closed: ", closeReason_[ranks.front()]),
        false);
    return;
  }

  pendingRecvs_[slot].push_back(std::move(recv));
}

void Context::cancelPendingRecvs(UnboundBuffer* buf) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = pendingRecvs_.begin(); it != pendingRecvs_.end();) {
    auto& queue = it->second;
    queue.erase(std::remove_if(queue.begin(), queue.end(),
                               [&](const PendingRecv& r) { return r.buf == buf; }),
                queue.end());
    it = queue.empty() ? pendingRecvs_.erase(it) : std::next(it);
  }
}

bool Context::claimPendingRecv(int rank, uint64_t slot, Claim* claim) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = pendingRecvs_.find(slot);
  if (it == pendingRecvs_.end()) {
    return false;
  }
  auto& queue = it->second;
  // 按发起顺序找第一个接受该 rank 的 recv。
  for (auto rit = queue.begin(); rit != queue.end(); ++rit) {
    if (std::find(rit->ranks.begin(), rit->ranks.end(), rank) ==
        rit->ranks.end()) {
      continue;
    }
    claim->buf = rit->buf;
    claim->offset = rit->offset;
    claim->nbytes = rit->nbytes;
    claim->buf->beginInflightRecv();
    queue.erase(rit);
    if (queue.empty()) {
      pendingRecvs_.erase(it);
    }
    return true;
  }
  return false;
}

void Context::deliverOrQueue(int rank, uint64_t slot, std::vector<char>&& data) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = pendingRecvs_.find(slot);
  if (it != pendingRecvs_.end()) {
    auto& queue = it->second;
    for (auto rit = queue.begin(); rit != queue.end(); ++rit) {
      if (std::find(rit->ranks.begin(), rit->ranks.end(), rank) ==
          rit->ranks.end()) {
        continue;
      }
      PendingRecv recv = std::move(*rit);
      queue.erase(rit);
      if (queue.empty()) {
        pendingRecvs_.erase(it);
      }
      completeWithData(recv, rank, data);
      return;
    }
  }
  unexpected_[rank][slot].push_back(
      UnexpectedMessage{nextArrival_++, std::move(data)});
}

void Context::handlePairClosed(int rank, const std::string& reason) {
  std::lock_guard<std::mutex> lock(mutex_);
  closed_[rank] = true;
  closeReason_[rank] = reason;
  // 所有来源都已关闭的 pending recv 永远不可能完成了，立即报错，
  // 这样等待它的线程不必一直等到超时。
  for (auto it = pendingRecvs_.begin(); it != pendingRecvs_.end();) {
    auto& queue = it->second;
    for (auto rit = queue.begin(); rit != queue.end();) {
      if (allRanksClosed(rit->ranks)) {
        rit->buf->handleRecvError(
            MakeString("Connection to rank ", rank, " closed: ", reason), false);
        rit = queue.erase(rit);
      } else {
        ++rit;
      }
    }
    it = queue.empty() ? pendingRecvs_.erase(it) : std::next(it);
  }
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
