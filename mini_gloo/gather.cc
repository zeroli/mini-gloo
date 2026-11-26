#include "mini_gloo/gather.h"

#include <cstring>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

void gather(GatherOptions& opts) {
  const auto& context = opts.context;
  transport::UnboundBuffer* in = opts.in.get();
  transport::UnboundBuffer* out = opts.out.get();
  const auto slot = Slot::build(kGatherSlotPrefix, opts.tag);

  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(opts.root >= 0 && opts.root < context->size, "Invalid root ", opts.root);
  MG_ENFORCE(in != nullptr, "Input buffer must be set");

  if (context->rank == opts.root) {
    const size_t chunkSize = in->size;
    MG_ENFORCE(out != nullptr, "Root must set output buffer");
    MG_ENFORCE_EQ(in->size * context->size, out->size);

    // 一次性对所有其它 rank 发起 recv，各自写入 output 的不同位置，
    // 然后再等待。这样所有 rank 的数据可以并行到达。
    for (int i = 0; i < context->size; i++) {
      if (i == context->rank) {
        continue;
      }
      out->recv(i, slot, i * chunkSize, chunkSize);
    }

    if (chunkSize > 0) {
      std::memcpy(static_cast<char*>(out->ptr) + context->rank * chunkSize,
                  in->ptr, chunkSize);
    }

    // 同一个 buffer 上挂了 size-1 个 recv，每次 waitRecv 消费一个完成事件。
    for (int i = 0; i < context->size; i++) {
      if (i == context->rank) {
        continue;
      }
      out->waitRecv(opts.timeout);
    }
  } else {
    in->send(opts.root, slot);
    in->waitSend(opts.timeout);
  }
}

} // namespace mini_gloo
