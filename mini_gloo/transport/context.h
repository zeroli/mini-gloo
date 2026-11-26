// 对应 gloo/transport/context.h
//
// 传输层 Context：属于同一个通信组的所有 Pair 的集合。
// 它与顶层 mini_gloo::Context（Step 06）的区别是：这里只关心传输细节。
#pragma once

#include <chrono>
#include <memory>
#include <vector>

#include "mini_gloo/transport/pair.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {
namespace transport {

class Context {
 public:
  Context(int rank, int size);
  virtual ~Context();

  const int rank;
  const int size;

  // 返回与 rank 之间的 Pair（可能为空）。越界抛 std::out_of_range。
  virtual std::unique_ptr<Pair>& getPair(int rank);

  // 为与 rank 之间的连接创建 Pair（尚未连接）。
  virtual std::unique_ptr<Pair>& createPair(int rank) = 0;

  // 创建一个与本 Context 关联（但不绑定到任何 Pair）的 buffer。
  // 之所以由 Context 创建：recv-from-any 需要在多个 Pair 之间做仲裁，
  // 这些共享状态保存在 Context 中。
  virtual std::unique_ptr<UnboundBuffer> createUnboundBuffer(
      void* ptr, size_t size) = 0;

  void setTimeout(std::chrono::milliseconds timeout) {
    timeout_ = timeout;
  }

  std::chrono::milliseconds getTimeout() const {
    return timeout_;
  }

 protected:
  // 下标为对端 rank；自己的位置为空。
  std::vector<std::unique_ptr<Pair>> pairs_;

  std::chrono::milliseconds timeout_{std::chrono::seconds(30)};
};

} // namespace transport
} // namespace mini_gloo
