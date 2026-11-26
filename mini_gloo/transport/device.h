// 对应 gloo/transport/device.h
//
// Device 是传输层的工厂和资源持有者：它代表“一块网卡/一个监听端口”。
// 一个 Device 可以服务多个 Context（多个通信组），每个 Context 再创建若干 Pair。
//
//   Device ──createContext──> Context ──createPair──> Pair
#pragma once

#include <memory>
#include <string>

namespace mini_gloo {
namespace transport {

class Context;

class Device {
 public:
  virtual ~Device() = default;

  virtual std::string str() const = 0;

  virtual std::shared_ptr<Context> createContext(int rank, int size) = 0;
};

} // namespace transport
} // namespace mini_gloo
