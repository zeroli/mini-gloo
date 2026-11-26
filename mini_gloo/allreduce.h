// 对应 gloo/allreduce.h
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "mini_gloo/context.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

namespace detail {

// 与 gloo 一样把所有参数放进一个 Impl 结构体，算法实现只依赖它。
struct AllreduceOptionsImpl {
  // 类型擦除的规约函数：c[i] = a[i] op b[i]，n 为元素个数（见 math.h）。
  using Func = std::function<void(void*, const void*, const void*, size_t)>;

  enum Algorithm {
    UNSPECIFIED = 0,
    RING_SIMPLE = 1,  // 基础环形算法（Step 09）
  };

  explicit AllreduceOptionsImpl(const std::shared_ptr<Context>& context)
      : context(context), timeout(context->getTimeout()) {}

  std::shared_ptr<Context> context;
  std::chrono::milliseconds timeout;
  Algorithm algorithm = UNSPECIFIED;

  // 输入可选（不设置则原地规约 output），输出必需。
  std::vector<std::unique_ptr<transport::UnboundBuffer>> in;
  std::vector<std::unique_ptr<transport::UnboundBuffer>> out;

  size_t elements = 0;
  size_t elementSize = 0;
  Func reduce;
  uint32_t tag = 0;
};

} // namespace detail

class AllreduceOptions {
 public:
  using Func = detail::AllreduceOptionsImpl::Func;
  using Algorithm = detail::AllreduceOptionsImpl::Algorithm;

  explicit AllreduceOptions(const std::shared_ptr<Context>& context)
      : impl_(context) {}

  void setAlgorithm(Algorithm algorithm) {
    impl_.algorithm = algorithm;
  }

  template <typename T>
  void setInput(T* ptr, size_t elements) {
    impl_.elements = elements;
    impl_.elementSize = sizeof(T);
    impl_.in.clear();
    impl_.in.push_back(
        impl_.context->createUnboundBuffer(ptr, elements * sizeof(T)));
  }

  template <typename T>
  void setOutput(T* ptr, size_t elements) {
    impl_.elements = elements;
    impl_.elementSize = sizeof(T);
    impl_.out.clear();
    impl_.out.push_back(
        impl_.context->createUnboundBuffer(ptr, elements * sizeof(T)));
  }

  void setReduceFunction(Func fn) {
    impl_.reduce = std::move(fn);
  }

  void setTag(uint32_t tag) {
    impl_.tag = tag;
  }

  void setTimeout(std::chrono::milliseconds timeout) {
    impl_.timeout = timeout;
  }

 protected:
  detail::AllreduceOptionsImpl impl_;

  friend void allreduce(const AllreduceOptions&);
};

// 所有 rank 的 input 逐元素规约，结果写入每个 rank 的 output。
void allreduce(const AllreduceOptions& opts);

} // namespace mini_gloo
