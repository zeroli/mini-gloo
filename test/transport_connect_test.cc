#include <chrono>
#include <memory>
#include <vector>

#include "mini_gloo/common/error.h"
#include "mini_gloo/transport/tcp/context.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/pair.h"
#include "test/mini_test.h"
#include "test/transport_util.h"

using namespace mini_gloo;
using namespace std::chrono_literals;
namespace tcp = mini_gloo::transport::tcp;

namespace {

void expectFullyConnected(test::Mesh& mesh) {
  const int size = static_cast<int>(mesh.contexts.size());
  for (int i = 0; i < size; i++) {
    for (int j = 0; j < size; j++) {
      if (i != j) {
        EXPECT_TRUE(mesh[i]->getPair(j)->isConnected());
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
  auto mesh = test::connectAll(2);
  expectFullyConnected(*mesh);
}

TEST(TcpPair, ConnectFullMeshFourRanks) {
  auto mesh = test::connectAll(4);
  expectFullyConnected(*mesh);
}

TEST(TcpPair, SharedDeviceRoutesBySequenceNumber) {
  // 所有 rank 共用一个 Device（一个监听端口），完全依靠 seq 区分连接。
  auto device = tcp::CreateDevice(tcp::attr());
  std::vector<std::shared_ptr<transport::Device>> devices(3, device);
  auto mesh = test::connectAll(devices);
  expectFullyConnected(*mesh);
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
