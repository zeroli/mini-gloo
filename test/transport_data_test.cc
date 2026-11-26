#include <algorithm>
#include <chrono>
#include <cstdint>
#include <numeric>
#include <thread>
#include <vector>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/transport/unbound_buffer.h"
#include "test/mini_test.h"
#include "test/transport_util.h"

using namespace mini_gloo;
using namespace std::chrono_literals;

TEST(TcpData, SendRecvRecvPostedFirst) {
  // recv 先发起：消息到达时走“快速路径”，直接读进用户 buffer。
  auto mesh = test::connectAll(2);
  const size_t n = 1 << 18;
  test::runRanks(2, [&](int rank) {
    std::vector<int> data(n);
    auto buf = (*mesh)[rank]->createUnboundBuffer(data.data(), n * sizeof(int));
    if (rank == 0) {
      std::this_thread::sleep_for(50ms);
      std::iota(data.begin(), data.end(), 0);
      buf->send(1, 7);
      buf->waitSend();
    } else {
      buf->recv(0, 7);
      int src = -1;
      EXPECT_TRUE(buf->waitRecv(&src));
      EXPECT_EQ(src, 0);
      for (size_t i = 0; i < n; i++) {
        ASSERT_EQ(data[i], static_cast<int>(i));
      }
    }
  });
}

TEST(TcpData, SendRecvSendFirst) {
  // send 先发生：消息作为 unexpected 消息缓存，之后的 recv 直接从缓存取。
  auto mesh = test::connectAll(2);
  test::runRanks(2, [&](int rank) {
    std::vector<double> data(1000, rank == 0 ? 3.5 : 0.0);
    auto buf = (*mesh)[rank]->createUnboundBuffer(data.data(), data.size() * sizeof(double));
    if (rank == 0) {
      buf->send(1, 1);
      buf->waitSend();
    } else {
      std::this_thread::sleep_for(100ms);
      buf->recv(0, 1);
      buf->waitRecv();
      EXPECT_EQ(data.front(), 3.5);
      EXPECT_EQ(data.back(), 3.5);
    }
  });
}

TEST(TcpData, SlotsAreIndependent) {
  // 先发 slot 1 再发 slot 2，接收方先收 slot 2：slot 决定匹配，而不是到达顺序。
  auto mesh = test::connectAll(2);
  test::runRanks(2, [&](int rank) {
    int values[2] = {0, 0};
    auto buf = (*mesh)[rank]->createUnboundBuffer(values, sizeof(values));
    if (rank == 0) {
      values[0] = 111;
      values[1] = 222;
      buf->send(1, /*slot=*/1, 0, sizeof(int));
      buf->send(1, /*slot=*/2, sizeof(int), sizeof(int));
      buf->waitSend();
      buf->waitSend();
    } else {
      buf->recv(0, /*slot=*/2, 0, sizeof(int));
      buf->waitRecv();
      buf->recv(0, /*slot=*/1, sizeof(int), sizeof(int));
      buf->waitRecv();
      EXPECT_EQ(values[0], 222);
      EXPECT_EQ(values[1], 111);
    }
  });
}

TEST(TcpData, SameSlotIsFifo) {
  auto mesh = test::connectAll(2);
  test::runRanks(2, [&](int rank) {
    std::vector<int> values(3, 0);
    auto buf = (*mesh)[rank]->createUnboundBuffer(values.data(), 3 * sizeof(int));
    if (rank == 0) {
      values = {10, 20, 30};
      for (int i = 0; i < 3; i++) {
        buf->send(1, 5, i * sizeof(int), sizeof(int));
      }
      for (int i = 0; i < 3; i++) {
        buf->waitSend();
      }
    } else {
      // 同一 slot 的多条消息按发送顺序依次匹配按发起顺序排队的 recv。
      buf->recv(0, 5, 2 * sizeof(int), sizeof(int));
      buf->recv(0, 5, 1 * sizeof(int), sizeof(int));
      buf->recv(0, 5, 0 * sizeof(int), sizeof(int));
      for (int i = 0; i < 3; i++) {
        buf->waitRecv();
      }
      EXPECT_EQ(values[2], 10);
      EXPECT_EQ(values[1], 20);
      EXPECT_EQ(values[0], 30);
    }
  });
}

TEST(TcpData, RecvFromAny) {
  const int size = 4;
  auto mesh = test::connectAll(size);
  test::runRanks(size, [&](int rank) {
    if (rank == 0) {
      std::vector<int> values(size - 1, -1);
      auto buf = (*mesh)[0]->createUnboundBuffer(values.data(), values.size() * sizeof(int));
      for (int i = 0; i < size - 1; i++) {
        buf->recv(std::vector<int>{1, 2, 3}, 9, i * sizeof(int), sizeof(int));
      }
      std::vector<int> sources;
      for (int i = 0; i < size - 1; i++) {
        int src = -1;
        buf->waitRecv(&src);
        sources.push_back(src);
      }
      std::sort(sources.begin(), sources.end());
      std::sort(values.begin(), values.end());
      EXPECT_TRUE(sources == std::vector<int>({1, 2, 3}));
      EXPECT_TRUE(values == std::vector<int>({1, 2, 3}));
    } else {
      int value = rank;
      auto buf = (*mesh)[rank]->createUnboundBuffer(&value, sizeof(value));
      buf->send(0, 9);
      buf->waitSend();
    }
  });
}

TEST(TcpData, ZeroByteMessage) {
  auto mesh = test::connectAll(2);
  test::runRanks(2, [&](int rank) {
    auto buf = (*mesh)[rank]->createUnboundBuffer(nullptr, 0);
    if (rank == 0) {
      buf->send(1, 3);
      buf->waitSend();
    } else {
      buf->recv(0, 3);
      EXPECT_TRUE(buf->waitRecv());
    }
  });
}

TEST(TcpData, RingExchangeLargeMessages) {
  // 所有 rank 同时向右邻居发送 8MB、从左邻居接收。
  // 发送是同步的，但对端接收线程始终在读 socket，所以不会因为发送缓冲区满而死锁。
  const int size = 4;
  const size_t n = 2 << 20;
  auto mesh = test::connectAll(size);
  test::runRanks(size, [&](int rank) {
    std::vector<float> sendData(n, static_cast<float>(rank));
    std::vector<float> recvData(n, -1.0f);
    auto& ctx = (*mesh)[rank];
    auto sendBuf = ctx->createUnboundBuffer(sendData.data(), n * sizeof(float));
    auto recvBuf = ctx->createUnboundBuffer(recvData.data(), n * sizeof(float));
    const int right = (rank + 1) % size;
    const int left = (rank + size - 1) % size;
    recvBuf->recv(left, 0);
    sendBuf->send(right, 0);
    sendBuf->waitSend();
    recvBuf->waitRecv();
    EXPECT_EQ(recvData.front(), static_cast<float>(left));
    EXPECT_EQ(recvData.back(), static_cast<float>(left));
  });
}

TEST(TcpData, WaitRecvTimeout) {
  auto mesh = test::connectAll(2);
  int value = 0;
  auto buf = (*mesh)[1]->createUnboundBuffer(&value, sizeof(value));
  buf->recv(0, 1);
  EXPECT_THROW(buf->waitRecv(100ms), IoException);
}

TEST(TcpData, AbortWaitRecv) {
  auto mesh = test::connectAll(2);
  int value = 0;
  auto buf = (*mesh)[1]->createUnboundBuffer(&value, sizeof(value));
  buf->recv(0, 1);
  std::thread aborter([&] {
    std::this_thread::sleep_for(50ms);
    buf->abortWaitRecv();
  });
  EXPECT_FALSE(buf->waitRecv(5000ms));
  aborter.join();
}

TEST(TcpData, SizeMismatchIsAnError) {
  auto mesh = test::connectAll(2);
  test::runRanks(2, [&](int rank) {
    int values[2] = {1, 2};
    auto buf = (*mesh)[rank]->createUnboundBuffer(values, sizeof(values));
    if (rank == 0) {
      buf->send(1, 1, 0, sizeof(values));
      buf->waitSend();
    } else {
      buf->recv(0, 1, 0, sizeof(int));
      EXPECT_THROW(buf->waitRecv(), IoException);
    }
  });
}

TEST(TcpData, PeerCloseFailsPendingRecv) {
  // rank 0 直接销毁 Context（相当于进程退出），rank 1 上等待 rank 0 的 recv 应当
  // 立即失败，而不是等到超时。
  auto mesh = test::connectAll(2);
  test::runRanks(2, [&](int rank) {
    if (rank == 0) {
      std::this_thread::sleep_for(50ms);
      (*mesh)[0].reset();
    } else {
      int value = 0;
      auto buf = (*mesh)[1]->createUnboundBuffer(&value, sizeof(value));
      buf->recv(0, 1);
      const auto start = std::chrono::steady_clock::now();
      EXPECT_THROW(buf->waitRecv(), IoException);
      EXPECT_TRUE(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
      buf.reset();
      (*mesh)[1].reset();
    }
  });
}

TEST(TcpData, InvalidArguments) {
  auto mesh = test::connectAll(2);
  int value = 0;
  auto buf = (*mesh)[0]->createUnboundBuffer(&value, sizeof(value));
  EXPECT_THROW(buf->send(0, 1), EnforceNotMet);                       // 发给自己
  EXPECT_THROW(buf->send(1, 1, 0, 100), EnforceNotMet);               // 越界
  EXPECT_THROW(buf->recv(std::vector<int>{}, 1), EnforceNotMet);      // 空来源
}
