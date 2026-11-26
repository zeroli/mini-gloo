#include <chrono>
#include <filesystem>
#include <memory>
#include <string>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/context.h"
#include "mini_gloo/rendezvous/context.h"
#include "mini_gloo/rendezvous/file_store.h"
#include "mini_gloo/rendezvous/hash_store.h"
#include "mini_gloo/rendezvous/prefix_store.h"
#include "mini_gloo/transport/tcp/device.h"
#include "test/fixture.h"
#include "test/mini_test.h"

using namespace mini_gloo;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

void expectFullMesh(const std::shared_ptr<Context>& ctx) {
  for (int i = 0; i < ctx->size; i++) {
    if (i == ctx->rank) {
      EXPECT_FALSE(ctx->getPair(i));
    } else {
      ASSERT_TRUE(ctx->getPair(i));
      EXPECT_TRUE(ctx->getPair(i)->isConnected());
    }
  }
}

// 每个 rank 把自己的 rank 发给右邻居，从左邻居接收。
void ringPing(const std::shared_ptr<Context>& ctx) {
  if (ctx->size == 1) {
    return;
  }
  const int right = (ctx->rank + 1) % ctx->size;
  const int left = (ctx->rank + ctx->size - 1) % ctx->size;
  const auto slot = ctx->nextSlot();
  int out = ctx->rank;
  int in = -1;
  auto outBuf = ctx->createUnboundBuffer(&out, sizeof(out));
  auto inBuf = ctx->createUnboundBuffer(&in, sizeof(in));
  inBuf->recv(left, slot);
  outBuf->send(right, slot);
  inBuf->waitRecv();
  outBuf->waitSend();
  EXPECT_EQ(in, left);
}

} // namespace

TEST(Context, RankAndSizeValidation) {
  EXPECT_THROW(Context(2, 2), EnforceNotMet);
  EXPECT_THROW(Context(-1, 2), EnforceNotMet);
  EXPECT_THROW(Context(0, 0), EnforceNotMet);
}

TEST(Context, NextSlot) {
  Context ctx(0, 1);
  EXPECT_EQ(ctx.nextSlot(), 0);
  EXPECT_EQ(ctx.nextSlot(3), 1);
  EXPECT_EQ(ctx.nextSlot(), 4);
}

TEST(Context, ConnectFullMeshVariousSizes) {
  for (int size : {1, 2, 3, 5, 8}) {
    test::spawn(size, [](std::shared_ptr<Context> ctx) {
      expectFullMesh(ctx);
      ringPing(ctx);
    });
  }
}

TEST(Context, FileStoreRendezvous) {
  // 每个 rank 使用自己的 FileStore 实例，只共享目录 —— 和多进程场景完全一样。
  const auto dir = fs::temp_directory_path() /
      ("mini_gloo_ctx_" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(dir);
  const int size = 4;
  test::runRanks(size, [&](int rank) {
    auto store = std::make_shared<rendezvous::FileStore>(dir.string());
    auto dev = transport::tcp::CreateDevice(transport::tcp::attr());
    auto ctx = std::make_shared<rendezvous::Context>(rank, size);
    ctx->setTimeout(10s);
    ctx->connectFullMesh(store, dev);
    expectFullMesh(ctx);
    ringPing(ctx);
  });
  std::error_code ec;
  fs::remove_all(dir, ec);
}

TEST(Context, PrefixStoreAllowsMultipleGroups) {
  // 同一个底层 Store 上先后建立两个通信组，用前缀隔离 key。
  auto base = std::make_shared<rendezvous::HashStore>();
  for (const char* group : {"group0", "group1"}) {
    auto store = std::make_shared<rendezvous::PrefixStore>(group, base);
    test::spawn(3, store, [](std::shared_ptr<Context> ctx) { ringPing(ctx); });
  }
}

TEST(Context, MissingRankTimesOut) {
  auto store = std::make_shared<rendezvous::HashStore>();
  auto dev = transport::tcp::CreateDevice(transport::tcp::attr());
  auto ctx = std::make_shared<rendezvous::Context>(0, 2);
  ctx->setTimeout(200ms);
  EXPECT_THROW(ctx->connectFullMesh(store, dev), IoException);
}
