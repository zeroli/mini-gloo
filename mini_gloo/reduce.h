// 对应 gloo/reduce.h
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class ReduceOptions {
 public:
  using Func = std::function<void(void*, const void*, const void*, size_t)>;

  explicit ReduceOptions(const std::shared_ptr<Context>& context)
      : context(context), timeout(context->getTimeout()) {}

  // 可选：不设置时对 output 原地规约。
  template <typename T>
  void setInput(T* ptr, size_t elements) {
    this->elements = elements;
    this->elementSize = sizeof(T);
    this->in = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  // 所有 rank 都必须设置（非 root 用作算法的工作区），只有 root 的结果有意义。
  template <typename T>
  void setOutput(T* ptr, size_t elements) {
    this->elements = elements;
    this->elementSize = sizeof(T);
    this->out = context->createUnboundBuffer(ptr, elements * sizeof(T));
  }

  void setRoot(int root) {
    this->root = root;
  }

  void setReduceFunction(Func fn) {
    this->reduce = std::move(fn);
  }

  void setTag(uint32_t tag) {
    this->tag = tag;
  }

  void setMaxSegmentSize(size_t maxSegmentSize) {
    this->maxSegmentSize = maxSegmentSize;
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
  Func reduce;
  uint32_t tag = 0;
  static constexpr size_t kMaxSegmentSize = 1024 * 1024;
  size_t maxSegmentSize = kMaxSegmentSize;
  std::chrono::milliseconds timeout;

  friend void reduce(ReduceOptions&);
};

// 所有 rank 的 input 逐元素规约，结果只写入 root 的 output。
void reduce(ReduceOptions& opts);

} // namespace mini_gloo
