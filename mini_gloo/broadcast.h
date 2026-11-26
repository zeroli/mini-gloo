// 对应 gloo/broadcast.h
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class BroadcastOptions {
 public:
  explicit BroadcastOptions(const std::shared_ptr<Context>& context)
      : context(context), timeout(context->getTimeout()) {}

  // 可选：root 的输入。不设置时 root 直接广播 output 中的数据（原地广播）。
  template <typename T>
  void setInput(T* ptr, size_t elements) {
    this->elements = elements;
    this->elementSize = sizeof(T);
    this->in = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  // 必需：所有 rank 的输出。
  template <typename T>
  void setOutput(T* ptr, size_t elements) {
    this->elements = elements;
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
  size_t elements = 0;
  size_t elementSize = 0;
  int root = -1;
  uint32_t tag = 0;
  std::chrono::milliseconds timeout;

  friend void broadcast(BroadcastOptions&);
};

void broadcast(BroadcastOptions& opts);

} // namespace mini_gloo
