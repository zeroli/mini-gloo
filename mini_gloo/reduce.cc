#include "mini_gloo/reduce.h"

#include <algorithm>
#include <array>
#include <cstring>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/math.h"
#include "mini_gloo/ring_segments.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

// 环形 reduce = 环形 Reduce-Scatter + 把各 chunk 收集（gather）到 root。
//
// 与 allreduce 的区别只在第二阶段：allreduce 需要每个 rank 都得到全部结果（allgather），
// reduce 只需要 root 得到结果，所以每个 rank 把自己持有的那个完整 chunk 直接发给 root。
//
// Reduce-Scatter 部分与 Step 10 的流水线 ring 相同（发给 rank-1，从 rank+1 接收，
// 双缓冲，两个 segment 在途），区别在于规约时写 out = in op tmp：
// 直接以 input 为基底，省去了先把 input 拷贝到 output 的一步。
void reduce(ReduceOptions& opts) {
  if (opts.elements == 0) {
    return;
  }
  const auto& context = opts.context;
  transport::UnboundBuffer* in = opts.in.get();
  transport::UnboundBuffer* out = opts.out.get();
  const auto slot = Slot::build(kReduceSlotPrefix, opts.tag);

  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(opts.root >= 0 && opts.root < context->size, "Invalid root ", opts.root);
  MG_ENFORCE(opts.reduce != nullptr, "Reduce function must be set");
  MG_ENFORCE(out, "Output buffer must be set on all ranks");

  const size_t size = static_cast<size_t>(context->size);
  const size_t rank = static_cast<size_t>(context->rank);
  const int recvRank = static_cast<int>((rank + 1) % size);
  const int sendRank = static_cast<int>((rank + size - 1) % size);

  if (in == nullptr) {
    in = out;
  }
  const size_t totalBytes = opts.elements * opts.elementSize;
  MG_ENFORCE_EQ(in->size, totalBytes);
  MG_ENFORCE_EQ(out->size, totalBytes);

  if (size == 1) {
    if (in != out) {
      std::memcpy(out->ptr, in->ptr, totalBytes);
    }
    return;
  }

  // segment 大小：大约 totalBytes / (2*size)，不超过 maxSegmentSize，并是元素大小的倍数。
  const auto seg = detail::RingSegments::forReduce(
      totalBytes, opts.elementSize, opts.maxSegmentSize, size);
  MG_ENFORCE_EQ(seg.numSegments % size, size_t(0));
  MG_ENFORCE_GE(seg.numSegments, size * 2);
  const size_t numSegments = seg.numSegments;
  const size_t numSegmentsPerRank = seg.numSegmentsPerRank;
  const size_t segmentBytes = seg.segmentBytes;

  std::unique_ptr<uint8_t[]> tmpAllocation(new uint8_t[segmentBytes * 2]);
  auto tmpBuffer = context->createUnboundBuffer(tmpAllocation.get(), segmentBytes * 2);
  transport::UnboundBuffer* tmp = tmpBuffer.get();
  const std::array<size_t, 2> segmentOffset = {0, segmentBytes};

  auto computeReduceScatterOffsets = [&](size_t i) {
    return seg.offsets((rank + 1) * numSegmentsPerRank + i,
                       (rank + 2) * numSegmentsPerRank + i);
  };

  // 需要传递的 segment 数与 allreduce 相同：numSegments - numSegmentsPerRank。
  const size_t numIterations = numSegments - numSegmentsPerRank;
  for (size_t i = 0; i < numIterations + 2; i++) {
    if (i >= 2) {
      const auto prev = computeReduceScatterOffsets(i - 2);
      if (prev.recvLength > 0) {
        tmp->waitRecv(opts.timeout);
        opts.reduce(
            static_cast<uint8_t*>(out->ptr) + prev.recvOffset,
            static_cast<const uint8_t*>(in->ptr) + prev.recvOffset,
            static_cast<const uint8_t*>(tmp->ptr) + segmentOffset[i & 0x1],
            static_cast<size_t>(prev.recvLength) / opts.elementSize);
      }
      if (prev.sendLength > 0) {
        // 前 numSegmentsPerRank 次是从 input 发出的，之后从 output 发出。
        if (i - 2 < numSegmentsPerRank) {
          in->waitSend(opts.timeout);
        } else {
          out->waitSend(opts.timeout);
        }
      }
    }

    if (i < numIterations) {
      const auto cur = computeReduceScatterOffsets(i);
      if (cur.recvLength > 0) {
        tmp->recv(recvRank, slot, segmentOffset[i & 0x1],
                  static_cast<size_t>(cur.recvLength));
      }
      if (cur.sendLength > 0) {
        // 自己“起头”的 segment 只有本地数据，直接从 input 发出；
        // 之后发送的是已经叠加了邻居部分和的 output。
        if (i < numSegmentsPerRank) {
          in->send(sendRank, slot, cur.sendOffset, static_cast<size_t>(cur.sendLength));
        } else {
          out->send(sendRank, slot, cur.sendOffset, static_cast<size_t>(cur.sendLength));
        }
      }
    }
  }

  // 此时 rank r 的 output 中第 r 个 chunk 是完整的规约结果。Gather 到 root。
  const auto gatherSlot = slot + 1;
  if (context->rank == opts.root) {
    size_t numRecv = 0;
    for (size_t r = 0; r < size; r++) {
      if (r == rank) {
        continue;
      }
      const auto length = seg.chunkLength(r);
      if (length > 0) {
        out->recv(static_cast<int>(r), gatherSlot, seg.chunkOffset(r),
                  static_cast<size_t>(length));
        numRecv++;
      }
    }
    for (size_t i = 0; i < numRecv; i++) {
      out->waitRecv(opts.timeout);
    }
  } else {
    const auto length = seg.chunkLength(rank);
    if (length > 0) {
      out->send(opts.root, gatherSlot, seg.chunkOffset(rank), static_cast<size_t>(length));
      out->waitSend(opts.timeout);
    }
  }
}

} // namespace mini_gloo
