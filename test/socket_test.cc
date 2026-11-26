#include <chrono>
#include <cstdint>
#include <numeric>
#include <thread>
#include <vector>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/tcp/address.h"
#include "mini_gloo/transport/tcp/socket.h"
#include "test/mini_test.h"

using namespace mini_gloo;
using namespace mini_gloo::transport::tcp;
using namespace std::chrono_literals;

TEST(Address, SerializeRoundTrip) {
  Address a("10.1.2.3", 54321, 42);
  auto bytes = a.bytes();
  EXPECT_EQ(bytes.size(), Address::kSerializedSize);
  Address b(bytes);
  EXPECT_TRUE(a == b);
  EXPECT_EQ(b.ip(), std::string("10.1.2.3"));
  EXPECT_EQ(b.port(), 54321);
  EXPECT_EQ(b.getSeq(), 42);
  EXPECT_EQ(b.str(), std::string("10.1.2.3:54321$42"));
}

TEST(Address, UnsetSequenceNumber) {
  Address a("127.0.0.1", 80);
  EXPECT_EQ(a.getSeq(), Address::kSequenceNumberUnset);
  EXPECT_EQ(a.str(), std::string("127.0.0.1:80"));
  Address b(a.bytes());
  EXPECT_EQ(b.getSeq(), Address::kSequenceNumberUnset);
  EXPECT_EQ(a.withSeq(7).str(), std::string("127.0.0.1:80$7"));
}

TEST(Address, InvalidInput) {
  EXPECT_THROW(Address("not-an-ip", 1), EnforceNotMet);
  EXPECT_THROW(Address(std::vector<char>(3)), EnforceNotMet);
}

TEST(Address, FromHostname) {
  auto a = Address::fromHostname("localhost", 1234);
  EXPECT_EQ(a.port(), 1234);
  EXPECT_FALSE(a.ip().empty());
}

TEST(Socket, LoopbackTransfer) {
  auto listener = Socket::listen(Address("127.0.0.1", 0));
  const auto addr = listener.sockName();
  EXPECT_NE(addr.port(), 0);

  // 4MB 数据，远大于 socket 缓冲区，验证 writeAll/readAll 的循环逻辑。
  std::vector<uint32_t> data(1 << 20);
  std::iota(data.begin(), data.end(), 0u);

  std::thread client([&] {
    auto s = Socket::connect(addr, 5000ms);
    s.setNoDelay(true);
    s.writeAll(data.data(), data.size() * sizeof(uint32_t));
    s.shutdownWrite();
  });

  auto conn = listener.accept();
  std::vector<uint32_t> received(data.size());
  EXPECT_TRUE(conn.readAll(received.data(), received.size() * sizeof(uint32_t)));
  EXPECT_TRUE(received == data);

  // 对端 shutdownWrite 之后，再读会得到 EOF。
  char extra;
  EXPECT_FALSE(conn.readAll(&extra, 1));
  client.join();
}

TEST(Socket, PartialMessageThenEofThrows) {
  auto listener = Socket::listen(Address("127.0.0.1", 0));
  std::thread client([&] {
    auto s = Socket::connect(listener.sockName(), 5000ms);
    s.writeAll("abc", 3);
  });
  auto conn = listener.accept();
  client.join();
  char buf[8];
  EXPECT_THROW(conn.readAll(buf, sizeof(buf)), IoException);
}

TEST(Socket, PeerAndSockName) {
  auto listener = Socket::listen(Address("127.0.0.1", 0));
  Socket client = Socket::connect(listener.sockName(), 5000ms);
  Socket server = listener.accept();
  EXPECT_EQ(client.peerName().port(), listener.sockName().port());
  EXPECT_EQ(server.peerName().port(), client.sockName().port());
}

TEST(Socket, ConnectHonorsTimeout) {
  // 10.255.255.1 是一个通常不可路由的地址：SYN 发出后没有任何回应。
  // 阻塞式 connect 会等到操作系统的超时（几十秒到几分钟）；
  // 非阻塞 connect + select/poll 应当在我们给定的时间附近返回。
  // （如果所在网络直接报告“不可达”，connect 会更早失败，同样满足断言。）
  const auto start = std::chrono::steady_clock::now();
  EXPECT_THROW(Socket::connect(Address("10.255.255.1", 9), 300ms), IoException);
  EXPECT_TRUE(std::chrono::steady_clock::now() - start < 3000ms);
}

TEST(Socket, ConnectRetriesUntilListening) {
  // 先拿到一个空闲端口再关闭监听，稍后才重新监听：connect 应在“连接被拒绝”时重试。
  Address addr;
  {
    auto probe = Socket::listen(Address("127.0.0.1", 0));
    addr = probe.sockName();
  }
  Socket server;
  std::thread late([&] {
    std::this_thread::sleep_for(200ms);
    auto listener = Socket::listen(addr);
    server = listener.accept();
  });
  EXPECT_NO_THROW(Socket::connect(addr, 5000ms));
  late.join();
}
