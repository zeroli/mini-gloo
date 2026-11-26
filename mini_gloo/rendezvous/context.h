// 对应 gloo/rendezvous/context.h
//
// 通过 Store 完成 rendezvous、建立全连接的 Context。用法：
//
//   auto dev = transport::tcp::CreateDevice(attr);
//   auto store = std::make_shared<rendezvous::FileStore>("/tmp/rdzv");
//   auto ctx = std::make_shared<rendezvous::Context>(rank, size);
//   ctx->connectFullMesh(store, dev);
#pragma once

#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/rendezvous/store.h"
#include "mini_gloo/transport/device.h"

namespace mini_gloo {
namespace rendezvous {

class Context : public ::mini_gloo::Context {
 public:
  Context(int rank, int size);
  ~Context() override;

  // 与组内所有其它 rank 建立连接。所有 rank 都必须调用，且使用同一个 Store。
  void connectFullMesh(
      std::shared_ptr<Store> store,
      std::shared_ptr<transport::Device>& dev);
};

} // namespace rendezvous
} // namespace mini_gloo
