#include "mini_gloo/transport/tcp/context.h"

#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/pair.h"
#include "mini_gloo/transport/tcp/unbound_buffer.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

Context::Context(std::shared_ptr<Device> device, int rank, int size)
    : ::mini_gloo::transport::Context(rank, size),
      device_(std::move(device)),
      matcher_(size) {}

Context::~Context() {
  // 两阶段关闭：先对所有连接发送 FIN，再逐个等待对端的 FIN。
  // 如果逐个“发 FIN + 等 FIN”，可能出现 A 等 B、B 等 C、C 等 A 的循环等待。
  for (auto& pair : pairs_) {
    if (pair) {
      static_cast<Pair*>(pair.get())->closeWrite();
    }
  }
  for (auto& pair : pairs_) {
    if (pair) {
      pair->close();
    }
  }
  pairs_.clear();
}

std::unique_ptr<::mini_gloo::transport::Pair>& Context::createPair(int rank) {
  MG_ENFORCE(rank >= 0 && rank < size, "Invalid rank ", rank);
  MG_ENFORCE_NE(rank, this->rank, "Cannot create pair with self");
  pairs_[rank] = std::make_unique<Pair>(this, device_.get(), rank);
  return pairs_[rank];
}

std::unique_ptr<::mini_gloo::transport::UnboundBuffer>
Context::createUnboundBuffer(void* ptr, size_t size) {
  return std::make_unique<UnboundBuffer>(shared_from_this(), ptr, size);
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
