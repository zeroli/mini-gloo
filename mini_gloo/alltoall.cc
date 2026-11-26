#include "mini_gloo/alltoall.h"

#include <cstring>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

void alltoall(AlltoallOptions& opts) {
  const auto& context = opts.context;
  transport::UnboundBuffer* in = opts.in.get();
  transport::UnboundBuffer* out = opts.out.get();
  const auto slot = Slot::build(kAlltoallSlotPrefix, opts.tag);

  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(in != nullptr, "Input buffer must be set");
  MG_ENFORCE(out != nullptr, "Output buffer must be set");
  MG_ENFORCE_EQ(in->size % context->size, size_t(0));
  MG_ENFORCE_EQ(in->size, out->size);

  const size_t chunkSize = in->size / context->size;
  const int myRank = context->rank;
  const int worldSize = context->size;

  // 自己发给自己的那一段直接拷贝。
  if (chunkSize > 0) {
    std::memcpy(static_cast<char*>(out->ptr) + myRank * chunkSize,
                static_cast<char*>(in->ptr) + myRank * chunkSize, chunkSize);
  }

  // 第 i 轮：发给 rank+i，从 rank-i 接收。错开对端可以让每一轮中
  // 每个 rank 恰好发一份、收一份，避免所有人同时发给同一个 rank 造成拥塞。
  // 所有操作先全部发起，再统一等待。
  for (int i = 1; i < worldSize; i++) {
    const int sendRank = (myRank + i) % worldSize;
    const int recvRank = (myRank + worldSize - i) % worldSize;
    in->send(sendRank, slot, sendRank * chunkSize, chunkSize);
    out->recv(recvRank, slot, recvRank * chunkSize, chunkSize);
  }
  for (int i = 1; i < worldSize; i++) {
    in->waitSend(opts.timeout);
    out->waitRecv(opts.timeout);
  }
}

} // namespace mini_gloo
