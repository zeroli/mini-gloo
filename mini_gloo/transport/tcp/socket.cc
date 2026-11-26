#include "mini_gloo/transport/tcp/socket.h"

#include <algorithm>
#include <climits>
#include <thread>
#include <utility>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

namespace {

#ifdef _WIN32
using socklen_type = int;
#else
using socklen_type = socklen_t;
#endif

#if defined(MSG_NOSIGNAL)
// Linux：对端关闭后继续写不要产生 SIGPIPE 信号（否则进程会被杀死），而是返回 EPIPE。
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

// 单次 send/recv 的最大长度。Windows 的 send/recv 长度参数是 int。
constexpr size_t kMaxChunk = 1 << 30;

void closeNative(native_socket_t fd) {
#ifdef _WIN32
  ::closesocket(fd);
#else
  ::close(fd);
#endif
}

native_socket_t newSocket() {
  initNetwork();
  native_socket_t fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (fd == kInvalidSocket) {
    MG_THROW_IO_EXCEPTION("socket: ", socketErrorString(lastSocketError()));
  }
  return fd;
}

} // namespace

Socket::~Socket() {
  close();
}

Socket::Socket(Socket&& other) noexcept : fd_(other.fd_) {
  other.fd_ = kInvalidSocket;
}

Socket& Socket::operator=(Socket&& other) noexcept {
  if (this != &other) {
    close();
    fd_ = other.fd_;
    other.fd_ = kInvalidSocket;
  }
  return *this;
}

Socket Socket::listen(const Address& addr, int backlog) {
  Socket s(newSocket());
  const sockaddr_in sa = addr.getSockaddr();
  if (::bind(s.fd_, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa)) != 0) {
    MG_THROW_IO_EXCEPTION("bind ", addr.str(), ": ",
                          socketErrorString(lastSocketError()));
  }
  if (::listen(s.fd_, backlog) != 0) {
    MG_THROW_IO_EXCEPTION("listen: ", socketErrorString(lastSocketError()));
  }
  return s;
}

Socket Socket::connect(const Address& addr, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  const sockaddr_in sa = addr.getSockaddr();
  for (;;) {
    Socket s(newSocket());
    int rv = ::connect(s.fd_, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
    if (rv == 0) {
      return s;
    }
    const int err = lastSocketError();
    if (isInterrupted(err)) {
      continue;
    }
    if (isConnectionRefused(err) && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      continue;
    }
    MG_THROW_IO_EXCEPTION("connect ", addr.str(), ": ", socketErrorString(err));
  }
}

Socket Socket::accept() {
  for (;;) {
    native_socket_t fd = ::accept(fd_, nullptr, nullptr);
    if (fd != kInvalidSocket) {
      return Socket(fd);
    }
    const int err = lastSocketError();
    if (isInterrupted(err)) {
      continue;
    }
    MG_THROW_IO_EXCEPTION("accept: ", socketErrorString(err));
  }
}

void Socket::writeAll(const void* buf, size_t n) {
  const char* p = static_cast<const char*>(buf);
  while (n > 0) {
    const int len = static_cast<int>(std::min(n, kMaxChunk));
    const auto rv = ::send(fd_, p, len, kSendFlags);
    if (rv < 0) {
      const int err = lastSocketError();
      if (isInterrupted(err)) {
        continue;
      }
      MG_THROW_IO_EXCEPTION("send: ", socketErrorString(err));
    }
    p += rv;
    n -= static_cast<size_t>(rv);
  }
}

bool Socket::readAll(void* buf, size_t n) {
  char* p = static_cast<char*>(buf);
  size_t done = 0;
  while (done < n) {
    const int len = static_cast<int>(std::min(n - done, kMaxChunk));
    const auto rv = ::recv(fd_, p + done, len, 0);
    if (rv == 0) {
      if (done == 0) {
        return false;
      }
      MG_THROW_IO_EXCEPTION("Connection closed by peer after ", done, " of ",
                            n, " bytes");
    }
    if (rv < 0) {
      const int err = lastSocketError();
      if (isInterrupted(err)) {
        continue;
      }
      MG_THROW_IO_EXCEPTION("recv: ", socketErrorString(err));
    }
    done += static_cast<size_t>(rv);
  }
  return true;
}

void Socket::setNoDelay(bool on) {
  int flag = on ? 1 : 0;
  ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY,
               reinterpret_cast<const char*>(&flag), sizeof(flag));
}

void Socket::setRecvTimeout(std::chrono::milliseconds timeout) {
#ifdef _WIN32
  DWORD ms = static_cast<DWORD>(timeout.count());
  ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&ms), sizeof(ms));
#else
  timeval tv{};
  tv.tv_sec = static_cast<time_t>(timeout.count() / 1000);
  tv.tv_usec = static_cast<suseconds_t>((timeout.count() % 1000) * 1000);
  ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
}

void Socket::shutdownWrite() {
#ifdef _WIN32
  ::shutdown(fd_, SD_SEND);
#else
  ::shutdown(fd_, SHUT_WR);
#endif
}

void Socket::shutdownBoth() {
#ifdef _WIN32
  ::shutdown(fd_, SD_BOTH);
#else
  ::shutdown(fd_, SHUT_RDWR);
#endif
}

void Socket::close() {
  if (fd_ != kInvalidSocket) {
    closeNative(fd_);
    fd_ = kInvalidSocket;
  }
}

Address Socket::sockName() const {
  sockaddr_in sa{};
  socklen_type len = sizeof(sa);
  if (::getsockname(fd_, reinterpret_cast<sockaddr*>(&sa), &len) != 0) {
    MG_THROW_IO_EXCEPTION("getsockname: ", socketErrorString(lastSocketError()));
  }
  return Address(sa);
}

Address Socket::peerName() const {
  sockaddr_in sa{};
  socklen_type len = sizeof(sa);
  if (::getpeername(fd_, reinterpret_cast<sockaddr*>(&sa), &len) != 0) {
    MG_THROW_IO_EXCEPTION("getpeername: ", socketErrorString(lastSocketError()));
  }
  return Address(sa);
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
