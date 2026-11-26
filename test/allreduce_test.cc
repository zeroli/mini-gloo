#include <algorithm>
#include <cstdint>
#include <thread>
#include <vector>

#include "mini_gloo/allreduce.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/math.h"
#include "test/fixture.h"
#include "test/mini_test.h"

using namespace mini_gloo;

namespace {

// 每个 rank 的数据为 data[i] = rank * 1000 + i，规约求和后应为
// size * i + 1000 * size * (size - 1) / 2。
void checkSum(const std::shared_ptr<Context>& ctx, size_t elements,
              AllreduceOptions::Algorithm algorithm, bool inPlace) {
  std::vector<int64_t> input(elements);
  for (size_t i = 0; i < elements; i++) {
    input[i] = ctx->rank * 1000 + static_cast<int64_t>(i);
  }
  std::vector<int64_t> output(elements, -1);

  AllreduceOptions opts(ctx);
  opts.setAlgorithm(algorithm);
  if (inPlace) {
    output = input;
  } else {
    opts.setInput(input.data(), elements);
  }
  opts.setOutput(output.data(), elements);
  opts.setReduceFunction(&sum<int64_t>);
  allreduce(opts);

  const int64_t size = ctx->size;
  for (size_t i = 0; i < elements; i++) {
    const int64_t expected = size * static_cast<int64_t>(i) + 1000 * size * (size - 1) / 2;
    ASSERT_EQ(output[i], expected);
  }
}

} // namespace

TEST(Allreduce, SumVariousSizes) {
  for (int size : {1, 2, 3, 4, 5, 8}) {
    test::spawn(size, [&](std::shared_ptr<Context> ctx) {
      // 覆盖：元素数少于 rank 数（部分 chunk 为空）、不能整除、较大的数据。
      for (size_t elements : {size_t(1), size_t(3), size_t(7), size_t(1000),
                              size_t(1001), size_t((1 << 16) + 7)}) {
        for (auto algorithm : {AllreduceOptions::Algorithm::RING,
                               AllreduceOptions::Algorithm::RING_SIMPLE}) {
          checkSum(ctx, elements, algorithm, false);
          checkSum(ctx, elements, algorithm, true);
        }
      }
    });
  }
}

TEST(Allreduce, ManySmallSegments) {
  // 很小的 segment 上限会产生大量 segment，充分测试流水线的下标计算；
  // 10 字节不是 sizeof(int64_t) 的倍数，测试向元素大小取整的逻辑。
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    for (size_t maxSegmentSize : {size_t(8), size_t(10), size_t(100), size_t(4096)}) {
      const size_t elements = 12345;
      std::vector<int64_t> data(elements);
      for (size_t i = 0; i < elements; i++) {
        data[i] = ctx->rank + static_cast<int64_t>(i);
      }
      AllreduceOptions opts(ctx);
      opts.setOutput(data.data(), elements);
      opts.setReduceFunction(&sum<int64_t>);
      opts.setMaxSegmentSize(maxSegmentSize);
      allreduce(opts);
      for (size_t i = 0; i < elements; i++) {
        ASSERT_EQ(data[i], 4 * static_cast<int64_t>(i) + 6);
      }
    }
  });
}

TEST(Allreduce, MultipleLocalBuffers) {
  // 每个 rank 有 3 个输入、2 个输出：结果 = 所有 rank 所有输入之和，写到每个输出。
  for (auto algorithm : {AllreduceOptions::Algorithm::RING,
                         AllreduceOptions::Algorithm::RING_SIMPLE}) {
    test::spawn(3, [&](std::shared_ptr<Context> ctx) {
      const size_t n = 5000;
      std::vector<std::vector<float>> inputs(3, std::vector<float>(n));
      for (size_t k = 0; k < 3; k++) {
        std::fill(inputs[k].begin(), inputs[k].end(),
                  static_cast<float>(ctx->rank * 10 + k));
      }
      std::vector<std::vector<float>> outputs(2, std::vector<float>(n, -1.0f));
      AllreduceOptions opts(ctx);
      opts.setAlgorithm(algorithm);
      opts.setInputs(std::vector<float*>{inputs[0].data(), inputs[1].data(),
                                         inputs[2].data()}, n);
      opts.setOutputs(std::vector<float*>{outputs[0].data(), outputs[1].data()}, n);
      opts.setReduceFunction(&sum<float>);
      opts.setMaxSegmentSize(1000);
      allreduce(opts);
      // sum over r in {0,1,2}, k in {0,1,2} of (10r + k) = 90 + 9 = 99
      for (const auto& out : outputs) {
        EXPECT_EQ(out.front(), 99.0f);
        EXPECT_EQ(out[n / 2], 99.0f);
        EXPECT_EQ(out.back(), 99.0f);
      }
    });
  }
}

TEST(Allreduce, MultipleOutputsInPlace) {
  // 没有输入，多个输出：对所有输出规约，结果写回所有输出。
  test::spawn(2, [](std::shared_ptr<Context> ctx) {
    std::vector<int> a(100, 1), b(100, 2);
    AllreduceOptions opts(ctx);
    opts.setOutputs(std::vector<int*>{a.data(), b.data()}, 100);
    opts.setReduceFunction(&sum<int>);
    allreduce(opts);
    EXPECT_EQ(a[0], 6);
    EXPECT_EQ(b[99], 6);
  });
}

TEST(Allreduce, ZeroElementsIsNoop) {
  test::spawn(3, [](std::shared_ptr<Context> ctx) {
    AllreduceOptions opts(ctx);
    opts.setOutput<float>(nullptr, 0);
    opts.setReduceFunction(&sum<float>);
    allreduce(opts);
  });
}

TEST(Allreduce, MaxMinProduct) {
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    const size_t n = 100;
    std::vector<float> data(n);
    auto run = [&](AllreduceOptions::Func fn) {
      for (size_t i = 0; i < n; i++) {
        data[i] = static_cast<float>(ctx->rank + 1);
      }
      AllreduceOptions opts(ctx);
      opts.setOutput(data.data(), n);
      opts.setReduceFunction(fn);
      allreduce(opts);
    };
    run(&max<float>);
    EXPECT_EQ(data[0], 4.0f);
    run(&min<float>);
    EXPECT_EQ(data[n - 1], 1.0f);
    run(&product<float>);
    EXPECT_EQ(data[n / 2], 24.0f);
  });
}

TEST(Allreduce, CustomReduceFunction) {
  // 任意满足签名的函数都可以作为规约函数，这里是按位或。
  test::spawn(5, [](std::shared_ptr<Context> ctx) {
    std::vector<uint32_t> data(10, 1u << ctx->rank);
    AllreduceOptions opts(ctx);
    opts.setOutput(data.data(), data.size());
    opts.setReduceFunction([](void* c, const void* a, const void* b, size_t n) {
      auto* cc = static_cast<uint32_t*>(c);
      auto* aa = static_cast<const uint32_t*>(a);
      auto* bb = static_cast<const uint32_t*>(b);
      for (size_t i = 0; i < n; i++) {
        cc[i] = aa[i] | bb[i];
      }
    });
    allreduce(opts);
    EXPECT_EQ(data[0], 0x1fu);
    EXPECT_EQ(data[9], 0x1fu);
  });
}

TEST(Allreduce, ConcurrentWithDifferentTags) {
  test::spawn(4, [](std::shared_ptr<Context> ctx) {
    std::vector<int> a(5000, 1);
    std::vector<int> b(3000, 2);
    std::thread t([&] {
      AllreduceOptions opts(ctx);
      opts.setTag(1);
      opts.setOutput(a.data(), a.size());
      opts.setReduceFunction(&sum<int>);
      allreduce(opts);
    });
    AllreduceOptions opts(ctx);
    opts.setTag(2);
    opts.setOutput(b.data(), b.size());
    opts.setReduceFunction(&sum<int>);
    allreduce(opts);
    t.join();
    EXPECT_EQ(a.back(), 4);
    EXPECT_EQ(b.back(), 8);
  });
}

TEST(Allreduce, MissingReduceFunction) {
  test::spawn(2, [](std::shared_ptr<Context> ctx) {
    int value = 1;
    AllreduceOptions opts(ctx);
    opts.setOutput(&value, 1);
    EXPECT_THROW(allreduce(opts), EnforceNotMet);
  });
}
