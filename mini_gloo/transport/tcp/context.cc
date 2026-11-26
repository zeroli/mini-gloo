#include "mini_gloo/transport/tcp/context.h"

#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/pair.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

Context::Context(std::shared_ptr<Device> device, int rank, int size)
    : ::mini_gloo::transport::Context(rank, size), device_(std::move(device)) {}

Context::~Context() {
  // 先关闭并销毁所有 Pair，再释放 Device。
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
  pairs_[rank] = std::make_unique<Pair>(this, device_.get(), rank, getTimeout());
  return pairs_[rank];
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
