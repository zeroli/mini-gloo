#include <atomic>
#include <chrono>
#include <numeric>
#include <random>
#include <thread>
#include <vector>

#include "mini_gloo/barrier.h"
#include "mini_gloo/broadcast.h"
#include "mini_gloo/common/logging.h"
#include "test/fixture.h"
#include "test/mini_test.h"

using namespace mini_gloo;
using namespace std::chrono_literals;

TEST(Barrier, NoRankPassesEarly) {
  for (int size : {1, 2, 3, 4, 7}) {
    std::atomic<int> arrived{0};
    test::spawn(size, [&](std::shared_ptr<Context> ctx) {
      std::mt19937 rng(ctx->rank);
      for (int iter = 0; iter < 5; iter++) {
        // 随机延迟后到达屏障。
        std::this_thread::sleep_for(std::chrono::milliseconds(rng() % 5));
        arrived++;
        BarrierOptions opts(ctx);
        barrier(opts);
        // 通过屏障时，所有 rank 都必须已经到达本轮屏障。
        EXPECT_GE(arrived.load(), (iter + 1) * size);
        // 第二个屏障，保证进入下一轮前大家都检查完了 arrived。
        BarrierOptions opts2(ctx);
        opts2.setTag(1);
        barrier(opts2);
      }
    });
  }
}

TEST(Barrier, TimesOutWhenRankMissing) {
  test::spawn(2, [](std::shared_ptr<Context> ctx) {
    if (ctx->rank == 0) {
      BarrierOptions opts(ctx);
      opts.setTimeout(100ms);
      const auto start = std::chrono::steady_clock::now();
      EXPECT_THROW(barrier(opts), IoException);
      EXPECT_TRUE(std::chrono::steady_clock::now() - start < 400ms);
    } else {
      // rank 1 活着但不参与屏障。
      std::this_thread::sleep_for(500ms);
    }
  });
}

TEST(Broadcast, AllSizesAndRoots) {
  for (int size : {1, 2, 3, 5, 8}) {
    test::spawn(size, [&](std::shared_ptr<Context> ctx) {
      for (int root = 0; root < size; root++) {
        const size_t n = 1000 + root;
        std::vector<int> data(n, -1);
        if (ctx->rank == root) {
          std::iota(data.begin(), data.end(), root * 10000);
        }
        BroadcastOptions opts(ctx);
        opts.setRoot(root);
        opts.setOutput(data.data(), n);
        opts.setTag(static_cast<uint32_t>(root));
        broadcast(opts);
        for (size_t i = 0; i < n; i++) {
          ASSERT_EQ(data[i], static_cast<int>(root * 10000 + i));
        }
      }
    });
  }
}

TEST(Broadcast, SeparateInputOnRoot) {
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    std::vector<double> input(64, 2.5);
    std::vector<double> output(64, 0.0);
    BroadcastOptions opts(ctx);
    opts.setRoot(1);
    if (ctx->rank == 1) {
      opts.setInput(input.data(), input.size());
    }
    opts.setOutput(output.data(), output.size());
    broadcast(opts);
    EXPECT_EQ(output.front(), 2.5);
    EXPECT_EQ(output.back(), 2.5);
  });
}

TEST(Broadcast, LargeBuffer) {
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    std::vector<float> data(4 << 20, ctx->rank == 3 ? 7.0f : 0.0f);
    BroadcastOptions opts(ctx);
    opts.setRoot(3);
    opts.setOutput(data.data(), data.size());
    broadcast(opts);
    EXPECT_EQ(data[0], 7.0f);
    EXPECT_EQ(data[data.size() / 2], 7.0f);
    EXPECT_EQ(data.back(), 7.0f);
  });
}

TEST(Broadcast, ConcurrentOperationsWithDifferentTags) {
  // 每个 rank 用两个线程同时执行两个不同 root 的广播，靠 tag 区分。
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    std::vector<int> a(1000, ctx->rank == 0 ? 100 : 0);
    std::vector<int> b(1000, ctx->rank == 3 ? 300 : 0);
    std::thread t([&] {
      BroadcastOptions opts(ctx);
      opts.setRoot(0);
      opts.setTag(10);
      opts.setOutput(a.data(), a.size());
      broadcast(opts);
    });
    BroadcastOptions opts(ctx);
    opts.setRoot(3);
    opts.setTag(11);
    opts.setOutput(b.data(), b.size());
    broadcast(opts);
    t.join();
    EXPECT_EQ(a.back(), 100);
    EXPECT_EQ(b.back(), 300);
  });
}

TEST(Broadcast, InvalidArguments) {
  test::spawn(2, [](std::shared_ptr<Context> ctx) {
    int value = 0;
    BroadcastOptions opts(ctx);
    opts.setOutput(&value, 1);
    EXPECT_THROW(broadcast(opts), EnforceNotMet);  // root 未设置
    opts.setRoot(5);
    EXPECT_THROW(broadcast(opts), EnforceNotMet);  // root 越界
  });
}
