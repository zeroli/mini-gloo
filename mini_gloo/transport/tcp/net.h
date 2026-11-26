// 平台适配层：把 Winsock 和 POSIX socket 的差异集中在这一个文件里。
// 对应 gloo/common/win.h 以及 gloo/transport/tcp 中零散的平台分支。
#pragma once

#include <cstdint>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace mini_gloo {
namespace transport {
namespace tcp {

#ifdef _WIN32
using native_socket_t = SOCKET;
constexpr native_socket_t kInvalidSocket = INVALID_SOCKET;
#else
using native_socket_t = int;
constexpr native_socket_t kInvalidSocket = -1;
#endif

// 初始化网络库。Windows 上调用一次 WSAStartup，其它平台什么都不做。
// 可以重复调用，只有第一次生效。
void initNetwork();

// 最近一次 socket 调用的错误码（errno 或 WSAGetLastError()）。
int lastSocketError();

// 把错误码转换成可读字符串。
std::string socketErrorString(int err);

// 错误码是否表示“被信号中断，应当重试”。
bool isInterrupted(int err);

// 错误码是否表示“连接被拒绝”（对端还没开始监听）。
bool isConnectionRefused(int err);

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
