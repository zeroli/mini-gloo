// 对应 gloo/transport/address.h
//
// 传输层地址的抽象：只要求能序列化成字节（用于放进 Store 交换）和打印。
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace mini_gloo {
namespace transport {

class Address {
 public:
  // 序列化后地址的最大长度，Store 中交换的每个地址都不会超过它。
  static constexpr size_t kMaxByteSize = 192;

  virtual ~Address() = default;

  virtual std::vector<char> bytes() const = 0;

  virtual std::string str() const = 0;
};

} // namespace transport
} // namespace mini_gloo
