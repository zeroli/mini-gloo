#include "mini_gloo/rendezvous/context.h"

#include "mini_gloo/common/logging.h"

namespace mini_gloo {
namespace rendezvous {

Context::Context(int rank, int size) : ::mini_gloo::Context(rank, size) {}

Context::~Context() = default;

void Context::connectFullMesh(
    std::shared_ptr<Store> store,
    std::shared_ptr<transport::Device>& dev) {
  auto transportContext = dev->createContext(rank, size);
  transportContext->setTimeout(getTimeout());
  transportContext->createAndConnectAllPairs(std::move(store));

  device_ = dev;
  transportContext_ = std::move(transportContext);
}

} // namespace rendezvous
} // namespace mini_gloo
