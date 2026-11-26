// 对应 gloo/transport/tcp/context.h
//
// tcp::Context 负责创建和持有与各个 rank 的 Pair，并拥有一个 Matcher（见 matcher.h）。
// 之所以把 Matcher 放在 Context 而不是 Pair 中：recv-from-any 的一个 recv 可能被多个
// Pair 中的任意一个满足，需要一个由同组所有 Pair 共享的仲裁者。
#pragma once

#include <memory>

#include "mini_gloo/transport/context.h"
#include "mini_gloo/transport/tcp/matcher.h"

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

  std::unique_ptr<::mini_gloo::transport::UnboundBuffer> createUnboundBuffer(
      void* ptr, size_t size) override;

  Matcher& matcher() {
    return matcher_;
  }

 protected:
  // 持有 Device 的 shared_ptr，保证 Device（及其 Listener）比所有 Pair 活得久。
  std::shared_ptr<Device> device_;

  Matcher matcher_;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
