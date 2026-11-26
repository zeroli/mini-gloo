#include "mini_gloo/broadcast.h"

#include <cstring>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/math.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

void broadcast(BroadcastOptions& opts) {
  const auto& context = opts.context;
  transport::UnboundBuffer* in = opts.in.get();
  transport::UnboundBuffer* out = opts.out.get();
  const auto slot = Slot::build(kBroadcastSlotPrefix, opts.tag);

  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(opts.root >= 0 && opts.root < context->size, "Invalid root ", opts.root);
  MG_ENFORCE(out, "Output buffer must be set");
  if (context->rank == opts.root) {
    if (in) {
      MG_ENFORCE_EQ(in->size, out->size);
    } else {
      in = out;  // 原地广播
    }
  } else {
    MG_ENFORCE(!in, "Non-root may not specify input");
    in = out;  // 非 root 收到数据后还要从 output 转发出去
  }

  // 二项树（binomial tree）广播。
  //
  // 先把 rank 映射成“虚拟 rank”，使 root 的虚拟 rank 为 0。
  // 第 i 轮中，已经拿到数据的虚拟 rank v（v < 2^i）把数据发给 v + 2^i。
  // 共 ceil(log2(size)) 轮，每轮拥有数据的进程数翻倍：
  //
  //   size = 8:   i=0: 0→1
  //               i=1: 0→2, 1→3
  //               i=2: 0→4, 1→5, 2→6, 3→7
  //
  // 代码中用 mask 判断本轮是否参与：mask 从全 1 开始，每轮清掉第 i 位，
  // (vrank & mask) == 0 表示 vrank < 2^(i+1)，即本轮的发送者或接收者。
  const size_t vsize = static_cast<size_t>(context->size);
  const size_t vrank = (context->rank + vsize - opts.root) % vsize;
  const size_t dim = log2ceil(static_cast<uint32_t>(vsize));

  // send 可以异步完成（各轮之间不依赖 send 完成），recv 则必须完成后才能转发。
  size_t numSends = 0;
  size_t mask = (size_t(1) << dim) - 1;
  for (size_t i = 0; i < dim; i++) {
    mask ^= (size_t(1) << i);
    if ((vrank & mask) != 0) {
      continue;
    }
    const size_t vpeer = vrank ^ (size_t(1) << i);
    if (vpeer >= vsize) {
      continue;
    }
    const int peer = static_cast<int>((vpeer + opts.root) % vsize);
    if ((vrank & (size_t(1) << i)) == 0) {
      in->send(peer, slot);
      numSends++;
    } else {
      out->recv(peer, slot);
      out->waitRecv(opts.timeout);
    }
  }

  if (context->rank == opts.root && in != out) {
    std::memcpy(out->ptr, in->ptr, out->size);
  }

  for (size_t i = 0; i < numSends; i++) {
    in->waitSend(opts.timeout);
  }
}

} // namespace mini_gloo
