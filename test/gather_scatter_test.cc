#include <cstdint>
#include <numeric>
#include <vector>

#include "mini_gloo/allgather.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/gather.h"
#include "mini_gloo/scatter.h"
#include "test/fixture.h"
#include "test/mini_test.h"

using namespace mini_gloo;

namespace {

// rank r 的第 i 个元素取值。
int valueOf(int rank, size_t i) {
  return rank * 100000 + static_cast<int>(i);
}

} // namespace

TEST(Allgather, VariousSizes) {
  for (int size : {1, 2, 3, 4, 7}) {
    test::spawn(size, [&](std::shared_ptr<Context> ctx) {
      // 1 个元素时第一半为 0 字节，测试 0 字节消息；奇数个元素测试两半不等长。
      for (size_t n : {size_t(1), size_t(2), size_t(3), size_t(1000), size_t(4097)}) {
        std::vector<int> input(n);
        for (size_t i = 0; i < n; i++) {
          input[i] = valueOf(ctx->rank, i);
        }
        std::vector<int> output(n * size, -1);
        AllgatherOptions opts(ctx);
        opts.setInput(input.data(), n);
        opts.setOutput(output.data(), output.size());
        allgather(opts);
        for (int r = 0; r < size; r++) {
          for (size_t i = 0; i < n; i++) {
            ASSERT_EQ(output[r * n + i], valueOf(r, i));
          }
        }
      }
    });
  }
}

TEST(Allgather, InPlace) {
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    const size_t n = 10;
    std::vector<int> output(n * 4, -1);
    for (size_t i = 0; i < n; i++) {
      output[ctx->rank * n + i] = valueOf(ctx->rank, i);
    }
    AllgatherOptions opts(ctx);
    opts.setOutput(output.data(), output.size());
    allgather(opts);
    for (int r = 0; r < 4; r++) {
      EXPECT_EQ(output[r * n + n - 1], valueOf(r, n - 1));
    }
  });
}

TEST(Gather, EveryRoot) {
  const int size = 5;
  test::spawn(size, [&](std::shared_ptr<Context> ctx) {
    for (int root = 0; root < size; root++) {
      const size_t n = 333;
      std::vector<int> input(n);
      for (size_t i = 0; i < n; i++) {
        input[i] = valueOf(ctx->rank, i);
      }
      std::vector<int> output;
      GatherOptions opts(ctx);
      opts.setRoot(root);
      opts.setTag(static_cast<uint32_t>(root));
      opts.setInput(input.data(), n);
      if (ctx->rank == root) {
        output.assign(n * size, -1);
        opts.setOutput(output.data(), output.size());
      }
      gather(opts);
      if (ctx->rank == root) {
        for (int r = 0; r < size; r++) {
          for (size_t i = 0; i < n; i++) {
            ASSERT_EQ(output[r * n + i], valueOf(r, i));
          }
        }
      }
    }
  });
}

TEST(Scatter, EveryRoot) {
  const int size = 4;
  test::spawn(size, [&](std::shared_ptr<Context> ctx) {
    for (int root = 0; root < size; root++) {
      const size_t n = 1000;
      std::vector<std::vector<int>> inputs;
      ScatterOptions opts(ctx);
      opts.setRoot(root);
      opts.setTag(static_cast<uint32_t>(root));
      if (ctx->rank == root) {
        inputs.resize(size, std::vector<int>(n));
        std::vector<int*> ptrs;
        for (int r = 0; r < size; r++) {
          for (size_t i = 0; i < n; i++) {
            inputs[r][i] = valueOf(r, i) + root;
          }
          ptrs.push_back(inputs[r].data());
        }
        opts.setInputs(ptrs, n);
      }
      std::vector<int> output(n, -1);
      opts.setOutput(output.data(), n);
      scatter(opts);
      for (size_t i = 0; i < n; i++) {
        ASSERT_EQ(output[i], valueOf(ctx->rank, i) + root);
      }
    }
  });
}

TEST(Gather, InvalidArguments) {
  test::spawn(2, [](std::shared_ptr<Context> ctx) {
    int value = 0;
    GatherOptions opts(ctx);
    opts.setInput(&value, 1);
    EXPECT_THROW(gather(opts), EnforceNotMet);  // root 未设置
  });
}
