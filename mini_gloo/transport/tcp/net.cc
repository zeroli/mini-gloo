#include "mini_gloo/transport/tcp/net.h"

#include <cerrno>
#include <cstring>
#include <mutex>

#include "mini_gloo/common/logging.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

void initNetwork() {
#ifdef _WIN32
  static std::once_flag once;
  std::call_once(once, [] {
    WSADATA data;
    int rv = WSAStartup(MAKEWORD(2, 2), &data);
    MG_ENFORCE_EQ(rv, 0, "WSAStartup failed");
  });
#endif
}

int lastSocketError() {
#ifdef _WIN32
  return WSAGetLastError();
#else
  return errno;
#endif
}

std::string socketErrorString(int err) {
#ifdef _WIN32
  char buf[256] = {0};
  FormatMessageA(
      FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, static_cast<DWORD>(err), 0, buf, sizeof(buf), nullptr);
  std::string msg(buf);
  while (!msg.empty() && (msg.back() == '\n' || msg.back() == '\r')) {
    msg.pop_back();
  }
  return MakeString(msg, " (", err, ")");
#else
  return MakeString(std::strerror(err), " (", err, ")");
#endif
}

bool isInterrupted(int err) {
#ifdef _WIN32
  return err == WSAEINTR;
#else
  return err == EINTR;
#endif
}

bool isConnectionRefused(int err) {
#ifdef _WIN32
  return err == WSAECONNREFUSED;
#else
  return err == ECONNREFUSED;
#endif
}

bool isInProgress(int err) {
#ifdef _WIN32
  return err == WSAEWOULDBLOCK;
#else
  return err == EINPROGRESS;
#endif
}

void setNonBlocking(native_socket_t fd, bool nonBlocking) {
#ifdef _WIN32
  u_long mode = nonBlocking ? 1 : 0;
  ::ioctlsocket(fd, FIONBIO, &mode);
#else
  const int flags = ::fcntl(fd, F_GETFL, 0);
  ::fcntl(fd, F_SETFL, nonBlocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
#endif
}

void disableSigpipe(native_socket_t fd) {
#if defined(SO_NOSIGPIPE)
  int on = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
  (void)fd;
#endif
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
