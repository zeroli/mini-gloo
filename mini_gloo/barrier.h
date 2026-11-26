// 对应 gloo/barrier.h
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class BarrierOptions {
 public:
  explicit BarrierOptions(const std::shared_ptr<Context>& context);

  void setTag(uint32_t tag) {
    this->tag = tag;
  }

  void setTimeout(std::chrono::milliseconds timeout) {
    this->timeout = timeout;
  }

 protected:
  std::shared_ptr<Context> context;

  // 0 字节的 buffer：屏障只需要“消息到达”这一事件本身，不需要数据。
  std::unique_ptr<transport::UnboundBuffer> buffer;

  // 并发执行的多个操作必须使用不同的 tag。
  uint32_t tag = 0;

  std::chrono::milliseconds timeout;

  friend void barrier(BarrierOptions&);
};

// 所有 rank 都调用 barrier 之后，任何一个 rank 的 barrier 才会返回。
void barrier(BarrierOptions& opts);

} // namespace mini_gloo
