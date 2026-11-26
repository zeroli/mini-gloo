#include "mini_gloo/transport/tcp/listener.h"

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/helpers.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

Listener::Listener(const Address& bindAddress) {
  listener_ = Socket::listen(bindAddress);
  address_ = listener_.sockName();
  thread_ = std::thread(&Listener::acceptLoop, this);
}

Listener::~Listener() {
  done_ = true;
  // 阻塞在 accept() 中的线程无法被可移植地中断（Linux 上 close 一个正在
  // accept 的 fd 不保证唤醒）。最可靠的办法是自己连一下自己。
  try {
    Socket wake = Socket::connect(address_, std::chrono::seconds(1));
  } catch (const std::exception& e) {
    MG_WARN("Failed to wake up listener thread: ", e.what());
  }
  thread_.join();
}

Address Listener::nextAddress() {
  return address_.withSeq(nextSeq_++);
}

void Listener::acceptLoop() {
  while (!done_) {
    Socket socket;
    try {
      socket = listener_.accept();
    } catch (const std::exception& e) {
      if (!done_) {
        MG_ERROR("accept failed: ", e.what());
      }
      return;
    }
    if (done_) {
      return;
    }

    // 读取主动方写入的序列号。读失败说明这不是一条合法的 Pair 连接，直接丢弃。
    sequence_number_t seq = 0;
    try {
      if (!readSequenceNumber(socket, seq)) {
        continue;
      }
    } catch (const std::exception& e) {
      MG_WARN("Dropping connection without sequence number: ", e.what());
      continue;
    }

    {
      std::lock_guard<std::mutex> lock(m_);
      connected_[seq] = std::move(socket);
    }
    cv_.notify_all();
  }
}

Socket Listener::waitForConnection(
    sequence_number_t seq,
    std::chrono::milliseconds timeout) {
  std::unique_lock<std::mutex> lock(m_);
  auto ready = [&] { return connected_.count(seq) > 0; };
  if (timeout == kNoTimeout) {
    cv_.wait(lock, ready);
  } else if (!cv_.wait_for(lock, timeout, ready)) {
    MG_THROW_IO_EXCEPTION("Timed out waiting for connection with seq ", seq,
                          " on ", address_.str());
  }
  Socket socket = std::move(connected_[seq]);
  connected_.erase(seq);
  return socket;
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
