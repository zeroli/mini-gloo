#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include "mini_gloo/common/error.h"
#include "mini_gloo/transport/tcp/context.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/pair.h"
#include "test/mini_test.h"

using namespace mini_gloo;
using namespace std::chrono_literals;
namespace tcp = mini_gloo::transport::tcp;

namespace {

// 手工完成一次“全连接”：
//   1. 每个 rank 为每个对端创建 Pair，记录地址（相当于把地址写进 Store）；
//   2. 每个 rank 在自己的线程里，用对端地址 connect 所有 Pair。
// Step 06 会把这个流程封装成 connectFullMesh。
std::vector<std::shared_ptr<transport::Context>> connectAll(
    const std::vector<std::shared_ptr<transport::Device>>& devices) {
  const int size = static_cast<int>(devices.size());
  std::vector<std::shared_ptr<transport::Context>> contexts;
  // addrs[i][j] = rank i 上与 rank j 相连的 Pair 的地址
  std::vector<std::vector<std::vector<char>>> addrs(
      size, std::vector<std::vector<char>>(size));
  for (int i = 0; i < size; i++) {
    contexts.push_back(devices[i]->createContext(i, size));
    contexts[i]->setTimeout(5000ms);
    for (int j = 0; j < size; j++) {
      if (i != j) {
        addrs[i][j] = contexts[i]->createPair(j)->address().bytes();
      }
    }
  }

  std::vector<std::thread> threads;
  for (int i = 0; i < size; i++) {
    threads.emplace_back([&, i] {
      for (int j = 0; j < size; j++) {
        if (i != j) {
          EXPECT_NO_THROW(contexts[i]->getPair(j)->connect(addrs[j][i]));
        }
      }
    });
  }
  for (auto& t : threads) {
    t.join();
  }
  return contexts;
}

void expectFullyConnected(
    const std::vector<std::shared_ptr<transport::Context>>& contexts) {
  const int size = static_cast<int>(contexts.size());
  for (int i = 0; i < size; i++) {
    for (int j = 0; j < size; j++) {
      if (i != j) {
        EXPECT_TRUE(contexts[i]->getPair(j)->isConnected());
      }
    }
  }
}

} // namespace

TEST(TcpDevice, CreateDevice) {
  auto device = tcp::CreateDevice(tcp::attr());
  EXPECT_TRUE(device->str().find("tcp://127.0.0.1:") == 0);
}

TEST(TcpDevice, InitiatorIsAntisymmetric) {
  tcp::Address a("127.0.0.1", 1000, 0);
  tcp::Address b("127.0.0.1", 1000, 1);
  EXPECT_TRUE(tcp::Device::isInitiator(a, b) != tcp::Device::isInitiator(b, a));
}

TEST(TcpPair, ConnectTwoRanks) {
  std::vector<std::shared_ptr<transport::Device>> devices = {
      tcp::CreateDevice(tcp::attr()), tcp::CreateDevice(tcp::attr())};
  auto contexts = connectAll(devices);
  expectFullyConnected(contexts);
}

TEST(TcpPair, ConnectFullMeshFourRanks) {
  std::vector<std::shared_ptr<transport::Device>> devices;
  for (int i = 0; i < 4; i++) {
    devices.push_back(tcp::CreateDevice(tcp::attr()));
  }
  auto contexts = connectAll(devices);
  expectFullyConnected(contexts);
}

TEST(TcpPair, SharedDeviceRoutesBySequenceNumber) {
  // 所有 rank 共用一个 Device（一个监听端口），完全依靠 seq 区分连接。
  auto device = tcp::CreateDevice(tcp::attr());
  std::vector<std::shared_ptr<transport::Device>> devices(3, device);
  auto contexts = connectAll(devices);
  expectFullyConnected(contexts);
}

TEST(TcpPair, ConnectTimeout) {
  auto d0 = tcp::CreateDevice(tcp::attr());
  auto d1 = tcp::CreateDevice(tcp::attr());
  auto c0 = d0->createContext(0, 2);
  auto c1 = d1->createContext(1, 2);
  c0->setTimeout(200ms);
  c1->setTimeout(200ms);
  auto& p0 = c0->createPair(1);
  auto& p1 = c1->createPair(0);

  // 选出被动方，只让它 connect：它会一直等不到连接，最终超时。
  const auto& a0 = static_cast<const tcp::Address&>(p0->address());
  const auto& a1 = static_cast<const tcp::Address&>(p1->address());
  if (tcp::Device::isInitiator(a0, a1)) {
    EXPECT_THROW(p1->connect(a0.bytes()), IoException);
  } else {
    EXPECT_THROW(p0->connect(a1.bytes()), IoException);
  }
}
