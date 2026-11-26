// 对应 gloo/transport/tcp/helpers.h
//
// 建连握手中使用的小工具：按固定的大端格式读写整数。
#pragma once

#include <cstdint>

#include "mini_gloo/transport/tcp/address.h"
#include "mini_gloo/transport/tcp/socket.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

inline void writeUint64(Socket& socket, uint64_t value) {
  unsigned char buf[8];
  for (int i = 0; i < 8; i++) {
    buf[i] = static_cast<unsigned char>((value >> (56 - 8 * i)) & 0xff);
  }
  socket.writeAll(buf, sizeof(buf));
}

// 对端在发送任何字节前关闭连接时返回 false。
inline bool readUint64(Socket& socket, uint64_t& value) {
  unsigned char buf[8];
  if (!socket.readAll(buf, sizeof(buf))) {
    return false;
  }
  value = 0;
  for (int i = 0; i < 8; i++) {
    value = (value << 8) | buf[i];
  }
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
