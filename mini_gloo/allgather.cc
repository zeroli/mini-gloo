#include "mini_gloo/allgather.h"

#include <array>
#include <cstring>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

void allgather(AllgatherOptions& opts) {
  const auto& context = opts.context;
  transport::UnboundBuffer* in = opts.in.get();
  transport::UnboundBuffer* out = opts.out.get();
  const auto slot = Slot::build(kAllgatherSlotPrefix, opts.tag);

  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(out, "Output buffer must be set");

  // 环：从左邻居 (rank-1) 接收，发给右邻居 (rank+1)。
  const int size = context->size;
  const int recvRank = (size + context->rank - 1) % size;
  const int sendRank = (context->rank + 1) % size;
  MG_ENFORCE(recvRank == context->rank || context->getPair(recvRank),
             "missing connection to rank ", recvRank);
  MG_ENFORCE(sendRank == context->rank || context->getPair(sendRank),
             "missing connection to rank ", sendRank);

  if (in != nullptr) {
    MG_ENFORCE_EQ(out->size, in->size * size);
  } else {
    MG_ENFORCE_EQ(out->size % size, size_t(0));
  }

  const size_t inBytes = out->size / size;
  const size_t outBytes = out->size;

  // 把自己的贡献放到 output 中属于自己的位置。
  if (in != nullptr && inBytes > 0) {
    std::memcpy(static_cast<uint8_t*>(out->ptr) + context->rank * inBytes,
                in->ptr, inBytes);
  }

  if (size == 1 || outBytes == 0) {
    return;
  }

  // 每个 rank 的数据再分成两半，形成两级流水线：
  // 一半在转发的同时，另一半在接收。共 2 * (size - 1) 次迭代，
  // 第 i 次迭代处理第 (i / 2) 步的第 (i & 1) 半。
  //
  // 第 s 步（s = i / 2）：发送 segment[rank - s]（第 0 步是自己的数据，
  // 之后是上一步刚从左邻居收到的数据），接收 segment[rank - s - 1]。
  const std::array<size_t, 2> chunkSize = {inBytes / 2, inBytes - inBytes / 2};
  const std::array<size_t, 2> chunkOffset = {0, chunkSize[0]};

  for (int i = 0; i < (size - 1) * 2; i++) {
    const size_t sendSegment = size + context->rank - (i / 2);
    const size_t recvSegment = sendSegment - 1;
    const size_t sendOffset =
        ((sendSegment * inBytes) + chunkOffset[i & 0x1]) % outBytes;
    const size_t recvOffset =
        ((recvSegment * inBytes) + chunkOffset[i & 0x1]) % outBytes;
    const size_t bytes = chunkSize[i & 0x1];

    // 前两次迭代直接发起；之后每次先等待两次之前的操作完成，
    // 才能发起新的（第 s 步要发送的数据，正是第 s-1 步收到的同一半）。
    if (i >= 2) {
      out->waitSend(opts.timeout);
      out->waitRecv(opts.timeout);
    }
    out->send(sendRank, slot, sendOffset, bytes);
    out->recv(recvRank, slot, recvOffset, bytes);
  }

  // 等待最后两次迭代的操作。
  for (int i = 0; i < 2; i++) {
    out->waitSend(opts.timeout);
    out->waitRecv(opts.timeout);
  }
}

} // namespace mini_gloo
