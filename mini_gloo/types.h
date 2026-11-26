// 对应 gloo/types.h
//
// 新式集合操作不再向 Context 申请 slot，而是由调用者传入一个 tag（默认 0），
// 再由 Slot::build(集合类型前缀, tag) 计算出 64 位 slot：
//
//   63      56 55                    24 23           8 7        0
//   +---------+------------------------+--------------+----------+
//   | prefix  |        tag (32)        | unused (16)  | delta(8) |
//   +---------+------------------------+--------------+----------+
//
//   prefix：集合操作类型（allreduce、broadcast...），不同类型的操作即使 tag 相同也不冲突
//   tag   ：调用者指定，用于在同一个 Context 上并发执行多个同类操作
//   delta ：集合操作内部使用，最多 256 个互相独立的 send/recv 通道（slot + i）
//
// gloo 源码注释的说法是“8 位前缀、32 位 tag、8 位给集合操作内部使用、16 位保留”，
// 按 Slot::build 的实际实现，delta 加在最低位上，即上图的布局。
#pragma once

#include <cstdint>

namespace mini_gloo {

constexpr uint8_t kGatherSlotPrefix = 0x01;
constexpr uint8_t kAllgatherSlotPrefix = 0x02;
constexpr uint8_t kReduceSlotPrefix = 0x03;
constexpr uint8_t kAllreduceSlotPrefix = 0x04;
constexpr uint8_t kScatterSlotPrefix = 0x05;
constexpr uint8_t kBroadcastSlotPrefix = 0x06;
constexpr uint8_t kBarrierSlotPrefix = 0x07;
constexpr uint8_t kAlltoallSlotPrefix = 0x08;

class Slot {
 public:
  static Slot build(uint8_t prefix, uint32_t tag);

  // 可以直接当作 uint64_t 使用（传给 UnboundBuffer::send/recv）。
  operator uint64_t() const {
    return base_ + delta_;
  }

  // slot + i：得到同一集合操作内的第 i 个独立通道，越界（> 0xff）抛异常。
  Slot operator+(uint8_t i) const;

  // 字面量（int）版本，避免 `slot + 1` 在“Slot::operator+”与
  // “先隐式转成 uint64_t 再做内置加法”之间产生重载歧义。
  Slot operator+(int i) const;

 protected:
  Slot(uint64_t base, uint64_t delta) : base_(base), delta_(delta) {}

  const uint64_t base_;
  const uint64_t delta_;
};

} // namespace mini_gloo
