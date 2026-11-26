// 对应 gloo/transport/tcp/attr.h
#pragma once

#include <string>

namespace mini_gloo {
namespace transport {
namespace tcp {

struct attr {
  // 监听地址：IPv4 字符串或主机名。必须是其它 rank 能够访问到的地址。
  // 单机测试用 127.0.0.1；多机时填本机在集群网络中的 IP 或主机名。
  std::string hostname = "127.0.0.1";
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
