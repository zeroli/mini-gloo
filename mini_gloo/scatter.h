// 对应 gloo/scatter.h
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class ScatterOptions {
 public:
  explicit ScatterOptions(const std::shared_ptr<Context>& context)
      : context(context), timeout(context->getTimeout()) {}

  // 仅 root：size 个输入，第 i 个完整地发给 rank i。
  template <typename T>
  void setInputs(std::vector<T*> ptrs, size_t elements) {
    this->elementSize = sizeof(T);
    this->in.clear();
    for (T* ptr : ptrs) {
      this->in.push_back(context->createUnboundBuffer(ptr, elements * sizeof(T)));
    }
  }

  // 所有 rank：接收属于自己的那一份。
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
  std::vector<std::unique_ptr<transport::UnboundBuffer>> in;
  std::unique_ptr<transport::UnboundBuffer> out;
  size_t elementSize = 0;
  int root = -1;
  uint32_t tag = 0;
  std::chrono::milliseconds timeout;

  friend void scatter(ScatterOptions&);
};

void scatter(ScatterOptions& opts);

} // namespace mini_gloo
