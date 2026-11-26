#include <cstdint>
#include <vector>

#include "mini_gloo/alltoall.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/math.h"
#include "mini_gloo/reduce.h"
#include "test/fixture.h"
#include "test/mini_test.h"

using namespace mini_gloo;

TEST(Reduce, EveryRootVariousSizes) {
  for (int size : {1, 2, 3, 4, 6}) {
    test::spawn(size, [&](std::shared_ptr<Context> ctx) {
      for (size_t n : {size_t(1), size_t(5), size_t(1000), size_t(54321)}) {
        for (int root = 0; root < size; root++) {
          std::vector<int64_t> input(n);
          for (size_t i = 0; i < n; i++) {
            input[i] = ctx->rank * 1000 + static_cast<int64_t>(i);
          }
          std::vector<int64_t> output(n, -1);
          ReduceOptions opts(ctx);
          opts.setRoot(root);
          opts.setInput(input.data(), n);
          opts.setOutput(output.data(), n);
          opts.setReduceFunction(&sum<int64_t>);
          reduce(opts);
          if (ctx->rank == root) {
            const int64_t s = size;
            for (size_t i = 0; i < n; i++) {
              ASSERT_EQ(output[i], s * static_cast<int64_t>(i) + 1000 * s * (s - 1) / 2);
            }
          }
          // 输入不能被修改。
          EXPECT_EQ(input[n - 1], ctx->rank * 1000 + static_cast<int64_t>(n - 1));
        }
      }
    });
  }
}

TEST(Reduce, InPlaceAndSmallSegments) {
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    for (size_t maxSegmentSize : {size_t(4), size_t(64), size_t(1 << 20)}) {
      const size_t n = 3333;
      std::vector<float> data(n, static_cast<float>(ctx->rank + 1));
      ReduceOptions opts(ctx);
      opts.setRoot(2);
      opts.setOutput(data.data(), n);
      opts.setReduceFunction(&max<float>);
      opts.setMaxSegmentSize(maxSegmentSize);
      reduce(opts);
      if (ctx->rank == 2) {
        EXPECT_EQ(data.front(), 4.0f);
        EXPECT_EQ(data.back(), 4.0f);
      }
    }
  });
}

TEST(Alltoall, Transpose) {
  for (int size : {1, 2, 3, 5}) {
    test::spawn(size, [&](std::shared_ptr<Context> ctx) {
      const size_t chunk = 7;
      std::vector<int> input(chunk * size);
      for (int dst = 0; dst < size; dst++) {
        for (size_t k = 0; k < chunk; k++) {
          // 编码：来源 rank、目标 rank、段内下标
          input[dst * chunk + k] = ctx->rank * 10000 + dst * 100 + static_cast<int>(k);
        }
      }
      std::vector<int> output(chunk * size, -1);
      AlltoallOptions opts(ctx);
      opts.setInput(input.data(), input.size());
      opts.setOutput(output.data(), output.size());
      alltoall(opts);
      for (int src = 0; src < size; src++) {
        for (size_t k = 0; k < chunk; k++) {
          ASSERT_EQ(output[src * chunk + k],
                    src * 10000 + ctx->rank * 100 + static_cast<int>(k));
        }
      }
    });
  }
}

TEST(Alltoall, InvalidSize) {
  test::spawn(3, [](std::shared_ptr<Context> ctx) {
    std::vector<int> in(4), out(4);
    AlltoallOptions opts(ctx);
    opts.setInput(in.data(), in.size());
    opts.setOutput(out.data(), out.size());
    EXPECT_THROW(alltoall(opts), EnforceNotMet);  // 4 不能被 3 整除
  });
}
