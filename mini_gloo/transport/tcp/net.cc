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

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
