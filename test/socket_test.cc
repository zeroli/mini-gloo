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
