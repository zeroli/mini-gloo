// Matcher 的单元测试：不建立任何连接，直接调用 deliverOrQueue / handlePairClosed
// 模拟“接收线程收到了消息 / 连接断开”，从而确定性地测试匹配逻辑。
#include <chrono>
#include <cstring>
#include <memory>
#include <vector>

#include "mini_gloo/common/error.h"
#include "mini_gloo/transport/tcp/context.h"
#include "mini_gloo/transport/tcp/device.h"
#include "mini_gloo/transport/tcp/unbound_buffer.h"
#include "test/mini_test.h"

using namespace mini_gloo;
using namespace std::chrono_literals;
namespace tcp = mini_gloo::transport::tcp;

namespace {

struct Fixture {
  Fixture()
      : device(tcp::CreateDevice(tcp::attr())),
        context(std::static_pointer_cast<tcp::Context>(device->createContext(0, 4))) {}

  tcp::Matcher& matcher() {
    return context->matcher();
  }

  std::shared_ptr<transport::Device> device;
  std::shared_ptr<tcp::Context> context;
};

std::vector<char> bytesOf(int value) {
  std::vector<char> data(sizeof(int));
  std::memcpy(data.data(), &value, sizeof(int));
  return data;
}

} // namespace

TEST(Matcher, RecvFromAnyPicksEarliestArrival) {
  Fixture f;
  f.matcher().deliverOrQueue(3, 7, bytesOf(30));
  f.matcher().deliverOrQueue(1, 7, bytesOf(10));
  f.matcher().deliverOrQueue(2, 7, bytesOf(20));

  int value = 0;
  auto buf = f.context->createUnboundBuffer(&value, sizeof(value));
  int src = -1;
  buf->recv(std::vector<int>{1, 2, 3}, 7);
  ASSERT_TRUE(buf->waitRecv(&src, 1000ms));
  EXPECT_EQ(src, 3);
  EXPECT_EQ(value, 30);
  buf->recv(std::vector<int>{1, 2}, 7);
  ASSERT_TRUE(buf->waitRecv(&src, 1000ms));
  EXPECT_EQ(src, 1);
  EXPECT_EQ(value, 10);
}

TEST(Matcher, PendingRecvsMatchInPostOrder) {
  Fixture f;
  int values[2] = {0, 0};
  auto buf = f.context->createUnboundBuffer(values, sizeof(values));
  buf->recv(1, 5, 0, sizeof(int));
  buf->recv(1, 5, sizeof(int), sizeof(int));
  f.matcher().deliverOrQueue(1, 5, bytesOf(111));
  f.matcher().deliverOrQueue(1, 5, bytesOf(222));
  buf->waitRecv(1000ms);
  buf->waitRecv(1000ms);
  EXPECT_EQ(values[0], 111);
  EXPECT_EQ(values[1], 222);
}

TEST(Matcher, ClaimRegistersInflightRecv) {
  Fixture f;
  int value = 0;
  auto buf = f.context->createUnboundBuffer(&value, sizeof(value));
  buf->recv(2, 9);
  tcp::Matcher::Claim claim;
  EXPECT_FALSE(f.matcher().claimPendingRecv(1, 9, &claim));  // 来源不匹配
  ASSERT_TRUE(f.matcher().claimPendingRecv(2, 9, &claim));
  EXPECT_TRUE(claim.buf == static_cast<tcp::UnboundBuffer*>(buf.get()));
  EXPECT_EQ(claim.nbytes, sizeof(int));
  // 认领之后，模拟接收线程写入并完成。
  value = 42;
  claim.buf->handleRecvCompletion(2, /*inflight=*/true);
  EXPECT_TRUE(buf->waitRecv(1000ms));
  EXPECT_FALSE(f.matcher().claimPendingRecv(2, 9, &claim));  // 已被取走
}

TEST(Matcher, ClosedRankFailsPendingAndFutureRecvs) {
  Fixture f;
  int value = 0;
  auto pending = f.context->createUnboundBuffer(&value, sizeof(value));
  pending->recv(1, 3);
  f.matcher().handlePairClosed(1, "peer exited");
  EXPECT_THROW(pending->waitRecv(1000ms), IoException);

  auto later = f.context->createUnboundBuffer(&value, sizeof(value));
  later->recv(1, 4);
  EXPECT_THROW(later->waitRecv(1000ms), IoException);
}

TEST(Matcher, RecvFromAnySurvivesPartialClose) {
  // 只要还有一个来源没关闭，recv-from-any 就不应失败。
  Fixture f;
  int value = 0;
  auto buf = f.context->createUnboundBuffer(&value, sizeof(value));
  buf->recv(std::vector<int>{1, 2}, 6);
  f.matcher().handlePairClosed(1, "peer exited");
  f.matcher().deliverOrQueue(2, 6, bytesOf(7));
  int src = -1;
  EXPECT_TRUE(buf->waitRecv(&src, 1000ms));
  EXPECT_EQ(src, 2);
  EXPECT_EQ(value, 7);
}

TEST(Matcher, DestroyedBufferIsCancelled) {
  Fixture f;
  int value = 0;
  {
    auto buf = f.context->createUnboundBuffer(&value, sizeof(value));
    buf->recv(1, 8);
  }
  // buffer 已销毁，消息不能再匹配到它，只能缓存起来。
  tcp::Matcher::Claim claim;
  EXPECT_FALSE(f.matcher().claimPendingRecv(1, 8, &claim));
}
