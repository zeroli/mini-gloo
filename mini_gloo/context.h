// 对应 gloo/context.h
//
// 顶层 Context 是用户和集合算法使用的“通信组”对象（类似 MPI 的 communicator）：
//   - 身份：rank / size
//   - 资源：transport::Device 与 transport::Context（持有所有 Pair）
//   - 配置：默认超时
//   - 老式 API 的 slot 分配器 nextSlot()
//
// 它本身不负责建立连接，连接由子类 rendezvous::Context::connectFullMesh 完成。
#pragma once

#include <chrono>
#include <memory>

#include "mini_gloo/transport/context.h"
#include "mini_gloo/transport/device.h"
#include "mini_gloo/transport/pair.h"
#include "mini_gloo/transport/unbound_buffer.h"

namespace mini_gloo {

class Context {
 public:
  Context(int rank, int size);
  virtual ~Context();

  const int rank;
  const int size;

  // 新式集合算法不使用它（只用 Context 提供的 Pair / buffer），保留是为了与 gloo 的 API 对应。
  std::shared_ptr<transport::Device>& getDevice();

  std::unique_ptr<transport::Pair>& getPair(int i);

  // 创建与本通信组关联的 buffer。集合算法通过它与传输层解耦。
  std::unique_ptr<transport::UnboundBuffer> createUnboundBuffer(
      void* ptr, size_t size);

  // 分配连续 numToSkip 个 slot，返回第一个。
  // 这是 gloo 老式算法类的 slot 分配方式；新式算法改用 Slot::build(prefix, tag)（见 types.h），
  // 保留它是为了与 gloo 的 API 对应。
  int nextSlot(int numToSkip = 1);

  // 默认超时。连接建立之后修改也会立即作用于传输层（新的 buffer 等待、Pair 关闭等待等）。
  void setTimeout(std::chrono::milliseconds timeout);

  std::chrono::milliseconds getTimeout() const;

 protected:
  std::shared_ptr<transport::Device> device_;
  std::shared_ptr<transport::Context> transportContext_;
  int slot_ = 0;
  std::chrono::milliseconds timeout_;
};

} // namespace mini_gloo
