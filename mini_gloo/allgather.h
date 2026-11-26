// 对应 gloo/allgather.h
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class AllgatherOptions {
 public:
  explicit AllgatherOptions(const std::shared_ptr<Context>& context)
      : context(context), timeout(context->getTimeout()) {}

  // 可选：本 rank 的贡献（elements 个元素）。
  // 不设置时，认为本 rank 的贡献已经放在 output 中属于自己的位置（原地）。
  template <typename T>
  void setInput(T* ptr, size_t elements) {
    this->elementSize = sizeof(T);
    this->in = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  // 必需：size * 每个 rank 的元素个数。rank r 的数据位于第 r 段。
  template <typename T>
  void setOutput(T* ptr, size_t elements) {
    this->elementSize = sizeof(T);
    this->out = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  void setTag(uint32_t tag) {
    this->tag = tag;
  }

  void setTimeout(std::chrono::milliseconds timeout) {
    this->timeout = timeout;
  }

 protected:
  std::shared_ptr<Context> context;
  std::unique_ptr<transport::UnboundBuffer> in;
  std::unique_ptr<transport::UnboundBuffer> out;
  size_t elementSize = 0;
  uint32_t tag = 0;
  std::chrono::milliseconds timeout;

  friend void allgather(AllgatherOptions&);
};

void allgather(AllgatherOptions& opts);

} // namespace mini_gloo
