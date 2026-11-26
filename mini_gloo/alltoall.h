// 对应 gloo/alltoall.h
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class AlltoallOptions {
 public:
  explicit AlltoallOptions(const std::shared_ptr<Context>& context)
      : context(context), timeout(context->getTimeout()) {}

  // input 分成 size 段，第 i 段发给 rank i。
  template <typename T>
  void setInput(T* ptr, size_t elements) {
    this->elementSize = sizeof(T);
    this->in = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  // output 分成 size 段，第 i 段来自 rank i。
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

  friend void alltoall(AlltoallOptions&);
};

// 相当于把 size x size 的分块矩阵做一次转置：rank j 的 output[i] = rank i 的 input[j]。
void alltoall(AlltoallOptions& opts);

} // namespace mini_gloo
