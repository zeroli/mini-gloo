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
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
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

// 非阻塞 connect 返回的“正在进行中”（EINPROGRESS / WSAEWOULDBLOCK）。
bool isInProgress(int err);

// 切换 socket 的阻塞 / 非阻塞模式。
void setNonBlocking(native_socket_t fd, bool nonBlocking);

// 对端关闭后继续写入时，不要产生 SIGPIPE 信号（默认动作是杀死进程），而是返回 EPIPE。
//   - Windows：没有 SIGPIPE，什么都不做；
//   - Linux：每次 send 时传 MSG_NOSIGNAL（见 socket.cc 的 kSendFlags）；
//   - macOS/BSD：没有 MSG_NOSIGNAL，需要对每个 socket 设置 SO_NOSIGPIPE。
void disableSigpipe(native_socket_t fd);

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
