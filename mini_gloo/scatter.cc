#include "mini_gloo/scatter.h"

#include <cstring>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

void scatter(ScatterOptions& opts) {
  const auto& context = opts.context;
  auto& in = opts.in;
  auto& out = opts.out;
  const auto slot = Slot::build(kScatterSlotPrefix, opts.tag);

  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(opts.root >= 0 && opts.root < context->size, "Invalid root ", opts.root);
  MG_ENFORCE(out, "Output buffer must be set");

  if (context->rank == opts.root) {
    MG_ENFORCE_EQ(in.size(), static_cast<size_t>(context->size));
    for (const auto& buf : in) {
      MG_ENFORCE_EQ(buf->size, out->size);
    }

    // 一次性发起所有 send，再统一等待。
    for (int i = 0; i < context->size; i++) {
      if (i == context->rank) {
        continue;
      }
      in[i]->send(i, slot);
    }

    if (out->size > 0) {
      std::memcpy(out->ptr, in[context->rank]->ptr, out->size);
    }

    for (int i = 0; i < context->size; i++) {
      if (i == context->rank) {
        continue;
      }
      in[i]->waitSend(opts.timeout);
    }
  } else {
    out->recv(opts.root, slot);
    out->waitRecv(opts.timeout);
  }
}

} // namespace mini_gloo
