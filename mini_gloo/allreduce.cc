#include "mini_gloo/allreduce.h"

#include <algorithm>
#include <cstring>
#include <memory>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/math.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

namespace {

using Impl = detail::AllreduceOptionsImpl;

// 把 elements 个元素尽量均匀地分成 size 块，返回第 i 块的 [字节偏移, 字节长度)。
// 前 (elements % size) 块各多一个元素；elements < size 时部分块为空。
struct Chunk {
  size_t offset;
  size_t length;
};

Chunk chunkOf(size_t i, size_t size, size_t elements, size_t elementSize) {
  const size_t base = elements / size;
  const size_t rem = elements % size;
  const size_t count = base + (i < rem ? 1 : 0);
  const size_t first = i * base + std::min(i, rem);
  return Chunk{first * elementSize, count * elementSize};
}

// 基础环形 allreduce。
//
// 把数据分成 size 块（chunk），所有 rank 组成一个环：向右邻居 (rank+1) 发送，
// 从左邻居 (rank-1) 接收。分两个阶段，各 size-1 步：
//
// 1) Reduce-Scatter：第 s 步把 chunk[rank - s] 发给右边，从左边收到 chunk[rank - s - 1]
//    并规约进自己的同一块。size-1 步之后，rank r 持有完整规约结果的 chunk[r + 1]。
//
// 2) Allgather：第 s 步把 chunk[rank + 1 - s]（已是最终结果）发给右边，
//    从左边收到最终结果 chunk[rank - s]，直接写入 output。
//
// 以 size=3、每个 rank 的数据为 [a_r, b_r, c_r] 为例（下标为 rank）：
//
//   Reduce-Scatter                 rank0            rank1            rank2
//     初始                         a0 b0 c0         a1 b1 c1         a2 b2 c2
//     s=0: r 发 chunk[r]           .. .. c0+c2      a0+a1 .. ..      .. b1+b2 ..
//     s=1: r 发 chunk[r-1]         .. b0+b1+b2 ..   .. .. c0+c1+c2   a0+a1+a2 .. ..
//   结束时 rank r 拥有完整的 chunk[r+1]；Allgather 再绕环一圈把它们分发给所有人。
//
// 每个 rank 发送/接收的数据量都是 2 * (size-1)/size * 总数据量，与 rank 数几乎无关，
// 这就是环形算法“带宽最优”的含义。
void ringSimple(const Impl& opts) {
  const auto& context = opts.context;
  transport::UnboundBuffer* out = opts.out[0].get();
  const auto slot = Slot::build(kAllreduceSlotPrefix, opts.tag);
  const size_t size = static_cast<size_t>(context->size);
  const size_t rank = static_cast<size_t>(context->rank);
  const int right = static_cast<int>((rank + 1) % size);
  const int left = static_cast<int>((rank + size - 1) % size);

  auto chunk = [&](size_t i) {
    return chunkOf(i % size, size, opts.elements, opts.elementSize);
  };

  // 临时 buffer 用来接收左邻居发来的部分和，大小为最大的 chunk。
  const size_t maxChunkBytes = chunk(0).length;
  std::unique_ptr<uint8_t[]> tmpAllocation(new uint8_t[std::max<size_t>(maxChunkBytes, 1)]);
  auto tmp = context->createUnboundBuffer(tmpAllocation.get(), maxChunkBytes);
  auto* outPtr = static_cast<uint8_t*>(out->ptr);

  // 阶段 1：Reduce-Scatter（使用 slot）
  for (size_t s = 0; s + 1 < size; s++) {
    const Chunk send = chunk(rank + size - s);
    const Chunk recv = chunk(rank + size - s - 1);
    // 先发起 recv 再 send：消息到达时可以直接写入 tmp（零拷贝快速路径）。
    if (recv.length > 0) {
      tmp->recv(left, slot, 0, recv.length);
    }
    if (send.length > 0) {
      out->send(right, slot, send.offset, send.length);
    }
    if (recv.length > 0) {
      tmp->waitRecv(opts.timeout);
      opts.reduce(outPtr + recv.offset, outPtr + recv.offset, tmp->ptr,
                  recv.length / opts.elementSize);
    }
    if (send.length > 0) {
      out->waitSend(opts.timeout);
    }
  }

  // 阶段 2：Allgather（使用 slot + 1，与阶段 1 的消息完全隔离）
  const auto agSlot = slot + 1;
  for (size_t s = 0; s + 1 < size; s++) {
    const Chunk send = chunk(rank + 1 + size - s);
    const Chunk recv = chunk(rank + size - s);
    if (recv.length > 0) {
      out->recv(left, agSlot, recv.offset, recv.length);
    }
    if (send.length > 0) {
      out->send(right, agSlot, send.offset, send.length);
    }
    if (recv.length > 0) {
      out->waitRecv(opts.timeout);
    }
    if (send.length > 0) {
      out->waitSend(opts.timeout);
    }
  }
}

} // namespace

void allreduce(const AllreduceOptions& options) {
  const Impl& opts = options.impl_;
  if (opts.elements == 0) {
    return;
  }
  const auto& context = opts.context;

  MG_ENFORCE_EQ(opts.out.size(), size_t(1), "Exactly one output buffer is supported");
  MG_ENFORCE_LE(opts.in.size(), size_t(1), "At most one input buffer is supported");
  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(opts.reduce != nullptr, "Reduce function must be set");

  const size_t totalBytes = opts.elements * opts.elementSize;
  MG_ENFORCE_EQ(opts.out[0]->size, totalBytes);
  if (!opts.in.empty()) {
    MG_ENFORCE_EQ(opts.in[0]->size, totalBytes);
    // 非原地：先把输入拷贝到输出，之后所有计算都在输出上进行。
    if (opts.in[0]->ptr != opts.out[0]->ptr) {
      std::memcpy(opts.out[0]->ptr, opts.in[0]->ptr, totalBytes);
    }
  }

  if (context->size == 1) {
    return;
  }

  switch (opts.algorithm) {
    case Impl::UNSPECIFIED:
    case Impl::RING_SIMPLE:
      ringSimple(opts);
      break;
    default:
      MG_ENFORCE(false, "Algorithm not handled.");
  }
}

} // namespace mini_gloo
