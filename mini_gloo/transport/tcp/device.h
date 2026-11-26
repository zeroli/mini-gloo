// 对应 gloo/transport/tcp/device.h
#pragma once

#include <chrono>
#include <memory>
#include <string>

#include "mini_gloo/transport/device.h"
#include "mini_gloo/transport/tcp/address.h"
#include "mini_gloo/transport/tcp/attr.h"
#include "mini_gloo/transport/tcp/listener.h"
#include "mini_gloo/transport/tcp/socket.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

// 工厂函数：用户代码只依赖 transport::Device 接口。
std::shared_ptr<::mini_gloo::transport::Device> CreateDevice(const attr& attr);

class Device : public ::mini_gloo::transport::Device,
               public std::enable_shared_from_this<Device> {
 public:
  explicit Device(const attr& attr);
  ~Device() override;

  std::string str() const override;

  std::shared_ptr<::mini_gloo::transport::Context> createContext(
      int rank, int size) override;

  // 为新 Pair 分配地址：监听地址 + 新的序列号。
  Address nextAddress();

  // 建立与 remote 的连接。local 为本端 Pair 的地址。
  // 双方中地址较大的一方主动 connect（initiator），另一方被动等待 Listener 交付连接。
  Socket connect(
      const Address& local,
      const Address& remote,
      std::chrono::milliseconds timeout);

  // 判断本端是否是主动方。只要双方用同一个规则，就一定是一主一被。
  static bool isInitiator(const Address& local, const Address& remote);

 private:
  const attr attr_;
  std::unique_ptr<Listener> listener_;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
