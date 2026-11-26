#include "mini_gloo/transport/tcp/address.h"

#include <cstring>

#include "mini_gloo/common/logging.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

Address::Address(const std::string& ip, uint16_t port, sequence_number_t seq)
    : port_(port), seq_(seq) {
  initNetwork();
  in_addr addr{};
  int rv = inet_pton(AF_INET, ip.c_str(), &addr);
  MG_ENFORCE_EQ(rv, 1, "Invalid IPv4 address: ", ip);
  std::memcpy(&ip_, &addr, sizeof(ip_));
}

Address::Address(const sockaddr_in& sa, sequence_number_t seq)
    : port_(ntohs(sa.sin_port)), seq_(seq) {
  MG_ENFORCE_EQ(sa.sin_family, AF_INET, "Only IPv4 is supported");
  std::memcpy(&ip_, &sa.sin_addr, sizeof(ip_));
}

// 序列化格式（固定 14 字节，逐字段写入，避免结构体填充和字节序问题）：
//   [0, 4)   IPv4 地址（网络字节序，原样拷贝）
//   [4, 6)   端口（大端）
//   [6, 14)  seq（大端，int64）
std::vector<char> Address::bytes() const {
  std::vector<char> out(kSerializedSize);
  std::memcpy(out.data(), &ip_, 4);
  out[4] = static_cast<char>((port_ >> 8) & 0xff);
  out[5] = static_cast<char>(port_ & 0xff);
  const auto useq = static_cast<uint64_t>(seq_);
  for (int i = 0; i < 8; i++) {
    out[6 + i] = static_cast<char>((useq >> (56 - 8 * i)) & 0xff);
  }
  return out;
}

Address::Address(const std::vector<char>& bytes) {
  MG_ENFORCE_EQ(bytes.size(), kSerializedSize, "Invalid address size");
  std::memcpy(&ip_, bytes.data(), 4);
  const auto* p = reinterpret_cast<const unsigned char*>(bytes.data());
  port_ = static_cast<uint16_t>((p[4] << 8) | p[5]);
  uint64_t useq = 0;
  for (int i = 0; i < 8; i++) {
    useq = (useq << 8) | p[6 + i];
  }
  seq_ = static_cast<sequence_number_t>(useq);
}

Address Address::fromHostname(const std::string& hostname, uint16_t port) {
  initNetwork();
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* result = nullptr;
  int rv = getaddrinfo(hostname.c_str(), nullptr, &hints, &result);
  MG_ENFORCE_EQ(rv, 0, "getaddrinfo failed for host ", hostname);
  sockaddr_in sa{};
  std::memcpy(&sa, result->ai_addr, sizeof(sa));
  freeaddrinfo(result);
  sa.sin_port = htons(port);
  return Address(sa);
}

std::string Address::ip() const {
  in_addr addr{};
  std::memcpy(&addr, &ip_, sizeof(ip_));
  char buf[INET_ADDRSTRLEN] = {0};
  inet_ntop(AF_INET, &addr, buf, sizeof(buf));
  return std::string(buf);
}

std::string Address::str() const {
  auto s = MakeString(ip(), ":", port_);
  if (seq_ != kSequenceNumberUnset) {
    s += MakeString("$", seq_);
  }
  return s;
}

sockaddr_in Address::getSockaddr() const {
  sockaddr_in sa{};
  sa.sin_family = AF_INET;
  sa.sin_port = htons(port_);
  std::memcpy(&sa.sin_addr, &ip_, sizeof(ip_));
  return sa;
}

Address Address::withSeq(sequence_number_t seq) const {
  Address copy = *this;
  copy.seq_ = seq;
  return copy;
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
