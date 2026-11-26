#include "mini_gloo/barrier.h"

#include "mini_gloo/types.h"

namespace mini_gloo {

BarrierOptions::BarrierOptions(const std::shared_ptr<Context>& context)
    : context(context),
      buffer(context->createUnboundBuffer(nullptr, 0)),
      timeout(context->getTimeout()) {}

void barrier(BarrierOptions& opts) {
  const auto& context = opts.context;
  auto& buffer = opts.buffer;
  const auto slot = Slot::build(kBarrierSlotPrefix, opts.tag);

  // 传播屏障（dissemination barrier），见 Hensgen, Finkel, Manber,
  // "Two algorithms for barrier synchronization" (1988)。
  //
  // 第 k 轮（d = 2^k）：向 rank+d 发送通知，等待 rank-d 的通知。
  // ceil(log2(size)) 轮之后，每个 rank 都（直接或间接）收到了所有 rank 的通知。
  //
  // 例：size = 5，rank 0 的信息传播：
  //   d=1: 0 → 1
  //   d=2: {0,1} → {2,3}
  //   d=4: {0,1,2,3} → {4,0,1,2}    此时所有 rank 都“知道” rank 0 已到达
  for (size_t d = 1; d < static_cast<size_t>(context->size); d <<= 1) {
    const int size = context->size;
    const int dd = static_cast<int>(d);
    buffer->recv((size + context->rank - dd) % size, slot);
    buffer->send((context->rank + dd) % size, slot);
    buffer->waitRecv(opts.timeout);
    buffer->waitSend(opts.timeout);
  }
}

} // namespace mini_gloo
