// 环形算法的 segment 划分与偏移计算，被 allreduce（ring）和 reduce 共用。
// gloo 中这段逻辑在 allreduce.cc 和 reduce.cc 里各写了一份，这里抽成公共工具。
//
// 数据被切成 numSegments 个大小为 segmentBytes 的 segment，每个 rank 拥有连续的
// numSegmentsPerRank 个（一个 chunk）。由于向上取整，numSegments * segmentBytes
// 可能大于 totalBytes：末尾的 segment 可能不完整甚至为空。
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "mini_gloo/math.h"

namespace mini_gloo {
namespace detail {

struct RingSegments {
  size_t totalBytes = 0;
  size_t numSegments = 0;
  size_t numSegmentsPerRank = 0;
  size_t segmentBytes = 0;

  // 一次迭代中要发送和接收的 segment。
  // 长度用有符号数：<= 0 表示该 segment 完全超出数据范围，这次不需要收发。
  struct Offsets {
    size_t sendOffset;
    size_t recvOffset;
    int64_t sendLength;
    int64_t recvLength;
  };

  // segment 下标可以大于 numSegments（对其取模），便于写 (rank + k) * spr + i 这样的公式。
  Offsets offsets(size_t sendSegment, size_t recvSegment) const {
    Offsets r;
    r.sendOffset = (sendSegment % numSegments) * segmentBytes;
    r.recvOffset = (recvSegment % numSegments) * segmentBytes;
    r.sendLength = lengthAt(r.sendOffset, segmentBytes);
    r.recvLength = lengthAt(r.recvOffset, segmentBytes);
    return r;
  }

  size_t chunkBytes() const {
    return numSegmentsPerRank * segmentBytes;
  }

  // rank 拥有的 chunk 的字节偏移和（有符号）长度。
  size_t chunkOffset(size_t rank) const {
    return rank * chunkBytes();
  }
  int64_t chunkLength(size_t rank) const {
    return lengthAt(chunkOffset(rank), chunkBytes());
  }

  // allreduce 的划分：segment 数优先（每个 segment 不超过 maxSegmentSize）。
  // 至少 2*size 个 segment（每个 rank 至少 2 个，流水线才能重叠），
  // 并向上取整到 size 的倍数（所有 rank 执行完全对称的步骤）。
  static RingSegments forAllreduce(size_t totalBytes, size_t elementSize,
                                   size_t maxSegmentSize, size_t size) {
    RingSegments s;
    s.totalBytes = totalBytes;
    const size_t maxSegmentBytes = maxSegmentBytesFor(elementSize, maxSegmentSize);
    s.numSegments = roundUp(
        std::max((totalBytes + maxSegmentBytes - 1) / maxSegmentBytes, size * 2),
        size);
    s.numSegmentsPerRank = s.numSegments / size;
    s.segmentBytes =
        roundUp((totalBytes + s.numSegments - 1) / s.numSegments, elementSize);
    return s;
  }

  // reduce 的划分（与 gloo 的 reduce.cc 一致）：先定 segment 大小
  // ≈ totalBytes / (2*size)，再算 segment 数。
  static RingSegments forReduce(size_t totalBytes, size_t elementSize,
                                size_t maxSegmentSize, size_t size) {
    RingSegments s;
    s.totalBytes = totalBytes;
    const size_t maxSegmentBytes = maxSegmentBytesFor(elementSize, maxSegmentSize);
    s.segmentBytes = roundUp(
        std::min((totalBytes + size * 2 - 1) / (size * 2), maxSegmentBytes),
        elementSize);
    s.numSegments = roundUp(
        std::max((totalBytes + s.segmentBytes - 1) / s.segmentBytes, size * 2),
        size);
    s.numSegmentsPerRank = s.numSegments / size;
    return s;
  }

 private:
  int64_t lengthAt(size_t offset, size_t length) const {
    return std::min<int64_t>(
        static_cast<int64_t>(length),
        static_cast<int64_t>(totalBytes) - static_cast<int64_t>(offset));
  }

  // 必须是元素大小的整数倍，否则向上取整后会超过上限。
  static size_t maxSegmentBytesFor(size_t elementSize, size_t maxSegmentSize) {
    return elementSize * std::max<size_t>(1, maxSegmentSize / elementSize);
  }
};

} // namespace detail
} // namespace mini_gloo
