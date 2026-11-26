#include "mini_gloo/transport/tcp/device.h"

#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/context.h"
#include "mini_gloo/transport/tcp/helpers.h"

namespace mini_gloo {
namespace transport {
namespace tcp {

std::shared_ptr<::mini_gloo::transport::Device> CreateDevice(const attr& attr) {
  return std::make_shared<Device>(attr);
}

Device::Device(const attr& attr) : attr_(attr) {
  listener_ = std::make_unique<Listener>(Address::fromHostname(attr.hostname, 0));
  MG_DEBUG("Device listening on ", listener_->address().str());
}

Device::~Device() = default;

std::string Device::str() const {
  return MakeString("tcp://", listener_->address().str());
}

std::shared_ptr<::mini_gloo::transport::Context> Device::createContext(
    int rank, int size) {
  return std::make_shared<Context>(shared_from_this(), rank, size);
}

Address Device::nextAddress() {
  return listener_->nextAddress();
}

bool Device::isInitiator(const Address& local, const Address& remote) {
  // 按 (ip, port, seq) 的字节序比较。同一 Device 上的两个 Pair 互连时
  // ip 和 port 相同，但 seq 不同，因此比较结果总是确定的。
  return local.bytes() > remote.bytes();
}

Socket Device::connect(
    const Address& local,
    const Address& remote,
    std::chrono::milliseconds timeout) {
  if (isInitiator(local, remote)) {
    // 主动方：连接对端 Device 的监听端口，然后写入对端 Pair 的序列号。
    Socket socket = Socket::connect(remote, timeout);
    writeSequenceNumber(socket, remote.getSeq());
    return socket;
  }
  // 被动方：等待 Listener 收到携带本端序列号的连接。
  return listener_->waitForConnection(local.getSeq(), timeout);
}

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
