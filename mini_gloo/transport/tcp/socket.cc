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
// macOS 没有 MSG_NOSIGNAL，改用 socket 选项 SO_NOSIGPIPE，见 disableSigpipe()。
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

// 单次 send/recv 的最大长度。Windows 的 send/recv 长度参数是 int。
constexpr size_t kMaxChunk = 1 << 30;

// connectOnce 的特殊返回值：在截止时间内没有完成 TCP 握手。
constexpr int kConnectTimedOut = -1;

using Clock = std::chrono::steady_clock;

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
  disableSigpipe(fd);
  return fd;
}

// 等待非阻塞 connect 完成，最多等 ms 毫秒（ms < 0 表示无限等待）。
// 返回 >0 表示有结果（成功或失败，需要再查 SO_ERROR），0 表示超时，<0 表示出错。
int waitConnect(native_socket_t fd, int ms) {
#ifdef _WIN32
  // Windows 上非阻塞 connect 失败时 socket 出现在 exceptfds 中，而不是 writefds。
  fd_set writeSet;
  fd_set exceptSet;
  FD_ZERO(&writeSet);
  FD_ZERO(&exceptSet);
  FD_SET(fd, &writeSet);
  FD_SET(fd, &exceptSet);
  timeval tv{};
  tv.tv_sec = ms / 1000;
  tv.tv_usec = (ms % 1000) * 1000;
  return ::select(0, nullptr, &writeSet, &exceptSet, ms < 0 ? nullptr : &tv);
#else
  // POSIX 用 poll 而不是 select：select 无法处理 >= FD_SETSIZE 的 fd。
  pollfd pfd{};
  pfd.fd = fd;
  pfd.events = POLLOUT;
  return ::poll(&pfd, 1, ms);
#endif
}

// 尝试连接一次，返回 0（成功）、kConnectTimedOut，或 socket 错误码。
//
// 阻塞式 connect 的耗时由操作系统决定（对端不可达时 Windows 约 21 秒、Linux 可达 2 分钟），
// 会无视我们的超时设置。因此临时切换到非阻塞模式，用 select/poll 等待握手完成。
int connectOnce(native_socket_t fd, const sockaddr_in& sa, Clock::time_point deadline,
                bool unlimited) {
  setNonBlocking(fd, true);
  int err = 0;
  if (::connect(fd, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa)) != 0) {
    err = lastSocketError();
    if (isInProgress(err)) {
      for (;;) {
        int ms = -1;
        if (!unlimited) {
          const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
              deadline - Clock::now());
          if (remaining.count() <= 0) {
            err = kConnectTimedOut;
            break;
          }
          ms = static_cast<int>(std::min<int64_t>(remaining.count(), INT_MAX));
        }
        const int n = waitConnect(fd, ms);
        if (n < 0) {
          err = lastSocketError();
          if (isInterrupted(err)) {
            continue;
          }
          break;
        }
        if (n == 0) {
          continue;  // 回到循环开头检查截止时间
        }
        int soError = 0;
        socklen_type len = sizeof(soError);
        ::getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soError), &len);
        err = soError;
        break;
      }
    }
  }
  setNonBlocking(fd, false);
  return err;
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
  const bool unlimited = timeout == kNoTimeout;
  const auto deadline = unlimited ? Clock::time_point::max() : Clock::now() + timeout;
  const sockaddr_in sa = addr.getSockaddr();
  for (;;) {
    Socket s(newSocket());
    const int err = connectOnce(s.fd_, sa, deadline, unlimited);
    if (err == 0) {
      return s;
    }
    if (err == kConnectTimedOut) {
      MG_THROW_IO_EXCEPTION("connect ", addr.str(), ": timed out after ",
                            timeout.count(), "ms");
    }
    if (isInterrupted(err)) {
      continue;
    }
    if (isConnectionRefused(err) && (unlimited || Clock::now() < deadline)) {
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
      disableSigpipe(fd);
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
