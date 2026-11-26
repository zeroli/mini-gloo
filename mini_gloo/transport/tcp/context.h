// 对应 gloo/transport/tcp/context.h
#pragma once

#include <memory>

#include "mini_gloo/transport/context.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

class Device;

class Context : public ::mini_gloo::transport::Context,
                public std::enable_shared_from_this<Context> {
 public:
  Context(std::shared_ptr<Device> device, int rank, int size);
  ~Context() override;

  std::unique_ptr<::mini_gloo::transport::Pair>& createPair(int rank) override;

 protected:
  // 持有 Device 的 shared_ptr，保证 Device（及其 Listener）比所有 Pair 活得久。
  std::shared_ptr<Device> device_;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
