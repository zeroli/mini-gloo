#include "mini_gloo/context.h"

#include "mini_gloo/common/logging.h"

namespace mini_gloo {

static constexpr std::chrono::seconds kTimeoutDefault{30};

Context::Context(int rank, int size)
    : rank(rank), size(size), timeout_(kTimeoutDefault) {
  MG_ENFORCE_GE(size, 1);
  MG_ENFORCE_GE(rank, 0);
  MG_ENFORCE_LT(rank, size);
}

Context::~Context() = default;

std::shared_ptr<transport::Device>& Context::getDevice() {
  MG_ENFORCE(device_, "Device not set!");
  return device_;
}

std::unique_ptr<transport::Pair>& Context::getPair(int i) {
  MG_ENFORCE(transportContext_, "Transport context not set!");
  return transportContext_->getPair(i);
}

std::unique_ptr<transport::UnboundBuffer> Context::createUnboundBuffer(
    void* ptr, size_t size) {
  MG_ENFORCE(transportContext_, "Transport context not set!");
  return transportContext_->createUnboundBuffer(ptr, size);
}

int Context::nextSlot(int numToSkip) {
  MG_ENFORCE_GT(numToSkip, 0);
  const int slot = slot_;
  slot_ += numToSkip;
  return slot;
}

void Context::setTimeout(std::chrono::milliseconds timeout) {
  MG_ENFORCE(timeout.count() >= 0, "Invalid timeout");
  timeout_ = timeout;
  if (transportContext_) {
    transportContext_->setTimeout(timeout);
  }
}

std::chrono::milliseconds Context::getTimeout() const {
  return timeout_;
}

} // namespace mini_gloo
