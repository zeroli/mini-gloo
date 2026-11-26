// 对应 gloo/transport/tcp/helpers.h
//
// 线路上的整数统一使用大端编码（握手的 seq/rank、消息头），与主机字节序无关。
#pragma once

#include <cstdint>

#include "mini_gloo/transport/tcp/address.h"
#include "mini_gloo/transport/tcp/socket.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

inline void encodeUint64(char* out, uint64_t value) {
  for (int i = 0; i < 8; i++) {
    out[i] = static_cast<char>((value >> (56 - 8 * i)) & 0xff);
  }
}

inline uint64_t decodeUint64(const char* in) {
  const auto* p = reinterpret_cast<const unsigned char*>(in);
  uint64_t value = 0;
  for (int i = 0; i < 8; i++) {
    value = (value << 8) | p[i];
  }
  return value;
}

inline void writeUint64(Socket& socket, uint64_t value) {
  char buf[8];
  encodeUint64(buf, value);
  socket.writeAll(buf, sizeof(buf));
}

// 对端在发送任何字节前关闭连接时返回 false。
inline bool readUint64(Socket& socket, uint64_t& value) {
  char buf[8];
  if (!socket.readAll(buf, sizeof(buf))) {
    return false;
  }
  value = decodeUint64(buf);
  return true;
}

inline void writeSequenceNumber(Socket& socket, sequence_number_t seq) {
  writeUint64(socket, static_cast<uint64_t>(seq));
}

inline bool readSequenceNumber(Socket& socket, sequence_number_t& seq) {
  uint64_t value = 0;
  if (!readUint64(socket, value)) {
    return false;
  }
  seq = static_cast<sequence_number_t>(value);
  return true;
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
