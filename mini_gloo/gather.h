// 对应 gloo/gather.h
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class GatherOptions {
 public:
  explicit GatherOptions(const std::shared_ptr<Context>& context)
      : context(context), timeout(context->getTimeout()) {}

  // 所有 rank：本 rank 的贡献。
  template <typename T>
  void setInput(T* ptr, size_t elements) {
    this->elementSize = sizeof(T);
    this->in = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  // 仅 root：size * 每个 rank 的元素个数，rank r 的数据放在第 r 段。
  template <typename T>
  void setOutput(T* ptr, size_t elements) {
    this->elementSize = sizeof(T);
    this->out = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  void setRoot(int root) {
    this->root = root;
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
  int root = -1;
  uint32_t tag = 0;
  std::chrono::milliseconds timeout;

  friend void gather(GatherOptions&);
};

void gather(GatherOptions& opts);

} // namespace mini_gloo
