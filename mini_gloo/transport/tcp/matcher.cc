#include "mini_gloo/transport/tcp/matcher.h"

#include <algorithm>
#include <cstring>

#include "mini_gloo/common/string.h"
#include "mini_gloo/transport/tcp/unbound_buffer.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

Matcher::Matcher(int size)
    : unexpected_(size), closed_(size, false), closeReason_(size) {}

bool Matcher::allRanksClosed(const std::vector<int>& ranks) const {
  return std::all_of(ranks.begin(), ranks.end(),
                     [&](int r) { return closed_[r]; });
}

void Matcher::completeWithData(const PendingRecv& recv, int rank,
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

bool Matcher::takePendingRecv(int rank, uint64_t slot, PendingRecv* out) {
  auto it = pendingRecvs_.find(slot);
  if (it == pendingRecvs_.end()) {
    return false;
  }
  auto& queue = it->second;
  for (auto rit = queue.begin(); rit != queue.end(); ++rit) {
    if (std::find(rit->ranks.begin(), rit->ranks.end(), rank) ==
        rit->ranks.end()) {
      continue;
    }
    *out = std::move(*rit);
    queue.erase(rit);
    if (queue.empty()) {
      pendingRecvs_.erase(it);
    }
    return true;
  }
  return false;
}

void Matcher::recvFromAny(UnboundBuffer* buf, uint64_t slot, size_t offset,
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

void Matcher::cancelPendingRecvs(UnboundBuffer* buf) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto it = pendingRecvs_.begin(); it != pendingRecvs_.end();) {
    auto& queue = it->second;
    queue.erase(std::remove_if(queue.begin(), queue.end(),
                               [&](const PendingRecv& r) { return r.buf == buf; }),
                queue.end());
    it = queue.empty() ? pendingRecvs_.erase(it) : std::next(it);
  }
}

bool Matcher::claimPendingRecv(int rank, uint64_t slot, Claim* claim) {
  std::lock_guard<std::mutex> lock(mutex_);
  PendingRecv recv;
  if (!takePendingRecv(rank, slot, &recv)) {
    return false;
  }
  claim->buf = recv.buf;
  claim->offset = recv.offset;
  claim->nbytes = recv.nbytes;
  // 必须在持锁期间登记：一旦释放锁，buffer 的析构函数就可能开始执行，
  // 它会等待 inflight 计数归零后才真正销毁。
  claim->buf->beginInflightRecv();
  return true;
}

void Matcher::deliverOrQueue(int rank, uint64_t slot, std::vector<char>&& data) {
  std::lock_guard<std::mutex> lock(mutex_);
  PendingRecv recv;
  if (takePendingRecv(rank, slot, &recv)) {
    completeWithData(recv, rank, data);
    return;
  }
  unexpected_[rank][slot].push_back(
      UnexpectedMessage{nextArrival_++, std::move(data)});
}

void Matcher::handlePairClosed(int rank, const std::string& reason) {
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
