// 集合通信测试夹具：在一个进程里用多个线程模拟多个 rank，
// 每个 rank 有自己的 Device，通过共享的 HashStore 完成 rendezvous。
#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include "mini_gloo/context.h"
#include "mini_gloo/rendezvous/context.h"
#include "mini_gloo/rendezvous/hash_store.h"
#include "mini_gloo/transport/tcp/device.h"
#include "test/transport_util.h"

namespace test {

using ContextFn = std::function<void(std::shared_ptr<mini_gloo::Context>)>;

// 用给定的 store 建立 size 个 rank 的全连接，并在每个 rank 的线程中执行 fn。
// fn 返回后各 rank 在自己的线程里销毁 Context（并行关闭）。
inline void spawn(
    int size,
    std::shared_ptr<mini_gloo::rendezvous::Store> store,
    const ContextFn& fn,
    std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
  runRanks(size, [&](int rank) {
    auto dev = mini_gloo::transport::tcp::CreateDevice(
        mini_gloo::transport::tcp::attr());
    auto ctx = std::make_shared<mini_gloo::rendezvous::Context>(rank, size);
    ctx->setTimeout(timeout);
    ctx->connectFullMesh(store, dev);
    fn(ctx);
  });
}

inline void spawn(int size, const ContextFn& fn,
                  std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
  spawn(size, std::make_shared<mini_gloo::rendezvous::HashStore>(), fn, timeout);
}

} // namespace test
