#include "mini_gloo/allreduce.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <memory>

#include "mini_gloo/common/logging.h"
#include "mini_gloo/math.h"
#include "mini_gloo/types.h"

namespace mini_gloo {

namespace {

using Impl = detail::AllreduceOptionsImpl;
using BufferVector = std::vector<std::unique_ptr<transport::UnboundBuffer>>;
using ReductionFunction = Impl::Func;

// 对 [offset, offset+length) 字节范围执行的本地操作。
using ReduceRangeFunction = std::function<void(size_t, size_t)>;
using BroadcastRangeFunction = std::function<void(size_t, size_t)>;

// 生成“本地规约”函数：把本进程所有输入在某个范围内规约到 out[0]。
// 在把一段数据发给邻居、或者把邻居发来的数据规约进来之前调用。
//   - 1 个输入：拷贝到 out[0]
//   - 多个输入：out[0] = in[0] op in[1] op ...
//   - 没有输入：out[0] = out[0] op out[1] op ...（原地）
ReduceRangeFunction genLocalReduceFunction(
    const BufferVector& in,
    const BufferVector& out,
    size_t elementSize,
    ReductionFunction fn) {
  if (in.size() == 1) {
    return [&in, &out](size_t offset, size_t length) {
      if (in[0]->ptr == out[0]->ptr) {
        return;  // 输入与输出是同一块内存
      }
      std::memcpy(static_cast<uint8_t*>(out[0]->ptr) + offset,
                  static_cast<const uint8_t*>(in[0]->ptr) + offset, length);
    };
  }
  if (in.size() > 1) {
    return [&in, &out, elementSize, fn](size_t offset, size_t length) {
      auto* dst = static_cast<uint8_t*>(out[0]->ptr) + offset;
      fn(dst, static_cast<const uint8_t*>(in[0]->ptr) + offset,
         static_cast<const uint8_t*>(in[1]->ptr) + offset, length / elementSize);
      for (size_t i = 2; i < in.size(); i++) {
        fn(dst, dst, static_cast<const uint8_t*>(in[i]->ptr) + offset,
           length / elementSize);
      }
    };
  }
  return [&out, elementSize, fn](size_t offset, size_t length) {
    auto* dst = static_cast<uint8_t*>(out[0]->ptr) + offset;
    for (size_t i = 1; i < out.size(); i++) {
      fn(dst, dst, static_cast<const uint8_t*>(out[i]->ptr) + offset,
         length / elementSize);
    }
  };
}

// 生成“本地广播”函数：把 out[0] 某个范围内的最终结果拷贝到其它 output。
BroadcastRangeFunction genLocalBroadcastFunction(const BufferVector& out) {
  return [&out](size_t offset, size_t length) {
    for (size_t i = 1; i < out.size(); i++) {
      std::memcpy(static_cast<uint8_t*>(out[i]->ptr) + offset,
                  static_cast<const uint8_t*>(out[0]->ptr) + offset, length);
    }
  };
}

// ---------------------------------------------------------------------------
// 基础环形算法（Step 09）：先整体做本地规约，在 out[0] 上跑环，最后整体本地广播。
// ---------------------------------------------------------------------------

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

void ringSimple(
    const Impl& opts,
    const ReduceRangeFunction& reduceInputs,
    const BroadcastRangeFunction& broadcastOutputs) {
  const auto& context = opts.context;
  transport::UnboundBuffer* out = opts.out[0].get();
  const auto slot = Slot::build(kAllreduceSlotPrefix, opts.tag);
  const size_t size = static_cast<size_t>(context->size);
  const size_t rank = static_cast<size_t>(context->rank);
  const int right = static_cast<int>((rank + 1) % size);
  const int left = static_cast<int>((rank + size - 1) % size);
  const size_t totalBytes = opts.elements * opts.elementSize;

  reduceInputs(0, totalBytes);

  auto chunk = [&](size_t i) {
    return chunkOf(i % size, size, opts.elements, opts.elementSize);
  };
  const size_t maxChunkBytes = chunk(0).length;
  std::unique_ptr<uint8_t[]> tmpAllocation(new uint8_t[std::max<size_t>(maxChunkBytes, 1)]);
  auto tmp = context->createUnboundBuffer(tmpAllocation.get(), maxChunkBytes);
  auto* outPtr = static_cast<uint8_t*>(out->ptr);

  // 阶段 1：Reduce-Scatter
  for (size_t s = 0; s + 1 < size; s++) {
    const Chunk send = chunk(rank + size - s);
    const Chunk recv = chunk(rank + size - s - 1);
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

  // 阶段 2：Allgather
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

  broadcastOutputs(0, totalBytes);
}

// ---------------------------------------------------------------------------
// 分段流水线环形算法（Step 10，与 gloo 的 ring() 一致）
// ---------------------------------------------------------------------------
//
// 与基础版的区别：
//
// 1. 每个 chunk 再切成多个 segment（至少 2 个），segment 大小有上限 maxSegmentSize。
//    总 segment 数 numSegments 向上取整到 size 的倍数（每个 rank 拥有相同数量的 segment），
//    且至少为 2 * size。
//
// 2. 流水线：任意时刻有两个 segment 的收发在途。第 i 次迭代发起 segment i 的 send/recv，
//    同时等待并规约第 i-2 次迭代收到的 segment。这样“网络传输”和“CPU 规约”在时间上重叠：
//
//       迭代:      0      1      2      3      4 ...
//       发起:     s0     s1     s2     s3     s4
//       等待+规约:               s0     s1     s2
//
//    临时 buffer 只需要 2 个 segment 大小（双缓冲：segmentOffset[i & 1]），而不是一个 chunk。
//
// 3. 数据流向与 Step 09 相反（与 gloo 一致）：发给 rank-1，从 rank+1 接收。
//    rank r 最终持有完整规约结果的是第 r 个 chunk（segment [r*spr, (r+1)*spr)）。
void ring(
    const Impl& opts,
    const ReduceRangeFunction& reduceInputs,
    const BroadcastRangeFunction& broadcastOutputs) {
  const auto& context = opts.context;
  const BufferVector& out = opts.out;
  const auto slot = Slot::build(kAllreduceSlotPrefix, opts.tag);
  const size_t totalBytes = opts.elements * opts.elementSize;
  const size_t size = static_cast<size_t>(context->size);
  const size_t rank = static_cast<size_t>(context->rank);

  const int recvRank = static_cast<int>((rank + 1) % size);
  const int sendRank = static_cast<int>((rank + size - 1) % size);
  MG_ENFORCE(context->getPair(recvRank), "missing connection to rank ", recvRank);
  MG_ENFORCE(context->getPair(sendRank), "missing connection to rank ", sendRank);

  // segment 的最大字节数必须是元素大小的整数倍，否则向上取整后会超过上限。
  const size_t maxSegmentBytes =
      opts.elementSize * std::max<size_t>(1, opts.maxSegmentSize / opts.elementSize);

  // segment 总数：至少 2*size（保证每个 rank 至少 2 个，流水线才能重叠），
  // 并向上取整到 size 的倍数（所有 rank 执行完全对称的步骤）。
  const size_t numSegments = roundUp(
      std::max((totalBytes + maxSegmentBytes - 1) / maxSegmentBytes, size * 2),
      size);
  MG_ENFORCE_EQ(numSegments % size, size_t(0));
  MG_ENFORCE_GE(numSegments, size * 2);
  const size_t numSegmentsPerRank = numSegments / size;
  const size_t segmentBytes =
      roundUp((totalBytes + numSegments - 1) / numSegments, opts.elementSize);

  // 双缓冲临时空间：两个 segment 同时在途。
  std::unique_ptr<uint8_t[]> tmpAllocation(new uint8_t[segmentBytes * 2]);
  auto tmpBuffer = context->createUnboundBuffer(tmpAllocation.get(), segmentBytes * 2);
  transport::UnboundBuffer* tmp = tmpBuffer.get();
  const std::array<size_t, 2> segmentOffset = {0, segmentBytes};

  // 偏移允许超出 totalBytes（最后几个 segment 可能是空的或不完整的），
  // 此时长度会小于 segmentBytes 甚至为负数，负数表示这一次不需要收发。
  struct Offsets {
    size_t sendOffset;
    size_t recvOffset;
    int64_t sendLength;
    int64_t recvLength;
  };
  auto makeOffsets = [&](size_t sendSegment, size_t recvSegment) {
    Offsets r;
    r.sendOffset = (sendSegment * segmentBytes) % (numSegments * segmentBytes);
    r.recvOffset = (recvSegment * segmentBytes) % (numSegments * segmentBytes);
    r.sendLength = std::min<int64_t>(
        static_cast<int64_t>(segmentBytes),
        static_cast<int64_t>(totalBytes) - static_cast<int64_t>(r.sendOffset));
    r.recvLength = std::min<int64_t>(
        static_cast<int64_t>(segmentBytes),
        static_cast<int64_t>(totalBytes) - static_cast<int64_t>(r.recvOffset));
    return r;
  };

  // Reduce-Scatter 第 i 次迭代：发送 segment[(rank+1)*spr + i]，接收 segment[(rank+2)*spr + i]。
  auto computeReduceScatterOffsets = [&](size_t i) {
    return makeOffsets((rank + 1) * numSegmentsPerRank + i,
                       (rank + 2) * numSegmentsPerRank + i);
  };

  // 迭代次数 = numSegments - numSegmentsPerRank（需要传递的 segment 数；
  // 自己最终持有的那个 chunk 不需要再发出去）+ 2（流水线排空：最后两次只等待不发起）。
  const size_t rsIterations = numSegments - numSegmentsPerRank + 2;
  for (size_t i = 0; i < rsIterations; i++) {
    if (i >= 2) {
      // 处理两次迭代之前发起的操作。
      const auto prev = computeReduceScatterOffsets(i - 2);
      if (prev.recvLength > 0) {
        // 先把本地输入规约到 out[0]（与等待网络数据重叠），再等邻居的数据。
        reduceInputs(prev.recvOffset, static_cast<size_t>(prev.recvLength));
        tmp->waitRecv(opts.timeout);
        opts.reduce(
            static_cast<uint8_t*>(out[0]->ptr) + prev.recvOffset,
            static_cast<const uint8_t*>(out[0]->ptr) + prev.recvOffset,
            static_cast<const uint8_t*>(tmp->ptr) + segmentOffset[i & 0x1],
            static_cast<size_t>(prev.recvLength) / opts.elementSize);
      }
      if (prev.sendLength > 0) {
        out[0]->waitSend(opts.timeout);
      }
    }

    // 除最后两次迭代外，发起新的 send/recv。
    if (i < numSegments - numSegmentsPerRank) {
      const auto cur = computeReduceScatterOffsets(i);
      if (cur.recvLength > 0) {
        tmp->recv(recvRank, slot, segmentOffset[i & 0x1],
                  static_cast<size_t>(cur.recvLength));
      }
      if (cur.sendLength > 0) {
        // 前 numSegmentsPerRank 次发送的是本 rank“起头”的 segment，此前没被规约过，
        // 需要先做本地规约；之后发送的都是刚刚规约过邻居数据的 segment。
        if (i < numSegmentsPerRank) {
          reduceInputs(cur.sendOffset, static_cast<size_t>(cur.sendLength));
        }
        out[0]->send(sendRank, slot, cur.sendOffset,
                     static_cast<size_t>(cur.sendLength));
      }
    }
  }

  // Allgather 第 i 次迭代：发送 segment[rank*spr + i]，接收 segment[(rank+1)*spr + i]。
  // 第一轮发送的正是本 rank 持有完整结果的 chunk。
  auto computeAllgatherOffsets = [&](size_t i) {
    return makeOffsets(rank * numSegmentsPerRank + i,
                       (rank + 1) * numSegmentsPerRank + i);
  };

  const size_t agIterations = numSegments - numSegmentsPerRank + 2;
  for (size_t i = 0; i < agIterations; i++) {
    if (i >= 2) {
      const auto prev = computeAllgatherOffsets(i - 2);
      if (prev.recvLength > 0) {
        out[0]->waitRecv(opts.timeout);
        broadcastOutputs(prev.recvOffset, static_cast<size_t>(prev.recvLength));
      }
      if (prev.sendLength > 0) {
        out[0]->waitSend(opts.timeout);
      }
    }
    if (i < numSegments - numSegmentsPerRank) {
      const auto cur = computeAllgatherOffsets(i);
      if (cur.recvLength > 0) {
        out[0]->recv(recvRank, slot, cur.recvOffset,
                     static_cast<size_t>(cur.recvLength));
      }
      if (cur.sendLength > 0) {
        out[0]->send(sendRank, slot, cur.sendOffset,
                     static_cast<size_t>(cur.sendLength));
        // 本 rank 自己的最终结果 segment 也要广播到其它本地 output。
        if (i < numSegmentsPerRank) {
          broadcastOutputs(cur.sendOffset, static_cast<size_t>(cur.sendLength));
        }
      }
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
  const BufferVector& in = opts.in;
  const BufferVector& out = opts.out;

  MG_ENFORCE_GT(out.size(), size_t(0), "Output buffer(s) must be set");
  MG_ENFORCE(opts.elementSize > 0);
  MG_ENFORCE(opts.reduce != nullptr, "Reduce function must be set");

  const size_t totalBytes = opts.elements * opts.elementSize;
  for (const auto& buf : out) {
    MG_ENFORCE_EQ(buf->size, totalBytes);
  }
  for (const auto& buf : in) {
    MG_ENFORCE_EQ(buf->size, totalBytes);
  }

  // 本地规约 / 本地广播函数。只有一个 output 且没有 input 时，二者都是空操作。
  const auto reduceInputs =
      genLocalReduceFunction(in, out, opts.elementSize, opts.reduce);
  const auto broadcastOutputs = genLocalBroadcastFunction(out);

  if (context->size == 1) {
    reduceInputs(0, totalBytes);
    broadcastOutputs(0, totalBytes);
    return;
  }

  switch (opts.algorithm) {
    case Impl::UNSPECIFIED:
    case Impl::RING:
      ring(opts, reduceInputs, broadcastOutputs);
      break;
    case Impl::RING_SIMPLE:
      ringSimple(opts, reduceInputs, broadcastOutputs);
      break;
    default:
      MG_ENFORCE(false, "Algorithm not handled.");
  }
}

} // namespace mini_gloo
