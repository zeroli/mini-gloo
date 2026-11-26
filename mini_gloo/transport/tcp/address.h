// 对应 gloo/transport/tcp/address.h
//
// TCP 地址 = IPv4 地址 + 端口 + 序列号(seq)。
//
// 序列号是 gloo TCP 传输的关键设计：一个 Device 只有一个监听端口，
// 但会被很多 Pair 共享。对端连进来时必须说明“我要连的是你的哪一个 Pair”，
// 这个标识就是 seq。seq == -1 表示这是 Device 监听 socket 本身的地址。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "mini_gloo/transport/address.h"
#include "mini_gloo/transport/tcp/net.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

using sequence_number_t = int64_t;

class Address : public ::mini_gloo::transport::Address {
 public:
  static constexpr sequence_number_t kSequenceNumberUnset = -1;

  // 序列化后的固定长度：4 字节 IP + 2 字节端口 + 8 字节 seq。
  static constexpr size_t kSerializedSize = 14;

  Address() = default;

  // ip 为点分十进制字符串，例如 "127.0.0.1"。
  Address(const std::string& ip, uint16_t port,
          sequence_number_t seq = kSequenceNumberUnset);

  explicit Address(const sockaddr_in& sa,
                   sequence_number_t seq = kSequenceNumberUnset);

  // 从 bytes() 的结果反序列化。
  explicit Address(const std::vector<char>& bytes);

  // 解析主机名（如 "localhost"）得到 IPv4 地址。
  static Address fromHostname(const std::string& hostname, uint16_t port = 0);

  std::vector<char> bytes() const override;

  // 形如 "127.0.0.1:54321$3"（$ 后为 seq，未设置时省略）。
  std::string str() const override;

  sockaddr_in getSockaddr() const;

  std::string ip() const;

  uint16_t port() const {
    return port_;
  }

  sequence_number_t getSeq() const {
    return seq_;
  }

  // 返回一个只有 seq 不同的新地址。
  Address withSeq(sequence_number_t seq) const;

  bool operator==(const Address& other) const {
    return ip_ == other.ip_ && port_ == other.port_ && seq_ == other.seq_;
  }

 private:
  // IPv4 地址，按网络字节序存储（与 sockaddr_in::sin_addr 一致）。
  uint32_t ip_ = 0;
  uint16_t port_ = 0;
  sequence_number_t seq_ = kSequenceNumberUnset;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
