#include <cstdint>
#include <stdexcept>
#include <vector>

#include "mini_gloo/math.h"
#include "mini_gloo/types.h"
#include "test/mini_test.h"

using namespace mini_gloo;

TEST(Slot, BitLayout) {
  const uint64_t slot = Slot::build(kAllreduceSlotPrefix, 0x12345678);
  EXPECT_EQ(slot >> 56, uint64_t(0x04));
  EXPECT_EQ((slot >> 24) & 0xffffffff, uint64_t(0x12345678));
  EXPECT_EQ(slot & 0xffffff, uint64_t(0));
}

TEST(Slot, DifferentCollectivesNeverCollide) {
  const uint64_t a = Slot::build(kAllreduceSlotPrefix, 7);
  const uint64_t b = Slot::build(kBroadcastSlotPrefix, 7);
  const uint64_t c = Slot::build(kAllreduceSlotPrefix, 8);
  EXPECT_NE(a, b);
  EXPECT_NE(a, c);
}

TEST(Slot, DeltaAndOverflow) {
  const auto base = Slot::build(kBarrierSlotPrefix, 1);
  const uint64_t s1 = base + 1;
  EXPECT_EQ(s1, static_cast<uint64_t>(base) + 1);
  const uint64_t chained = (base + 200) + 55;
  EXPECT_EQ(chained, static_cast<uint64_t>(base) + 255);
  EXPECT_THROW((base + 200) + 56, std::runtime_error);
}

TEST(Math, ReductionFunctions) {
  std::vector<int> a = {1, 5, -3};
  std::vector<int> b = {4, 2, -7};
  std::vector<int> c(3);
  sum<int>(c.data(), a.data(), b.data(), 3);
  EXPECT_TRUE(c == std::vector<int>({5, 7, -10}));
  product<int>(c.data(), a.data(), b.data(), 3);
  EXPECT_TRUE(c == std::vector<int>({4, 10, 21}));
  max<int>(c.data(), a.data(), b.data(), 3);
  EXPECT_TRUE(c == std::vector<int>({4, 5, -3}));
  min<int>(c.data(), a.data(), b.data(), 3);
  EXPECT_TRUE(c == std::vector<int>({1, 2, -7}));
}

TEST(Math, InPlaceReduction) {
  std::vector<float> a = {1.5f, 2.5f};
  std::vector<float> b = {0.5f, 0.5f};
  // c 与 a 指向同一块内存：a += b
  sum<float>(a.data(), a.data(), b.data(), 2);
  EXPECT_EQ(a[0], 2.0f);
  EXPECT_EQ(a[1], 3.0f);
}

TEST(Math, TypeErasedFunctionPointer) {
  // 集合算法中保存的就是这种函数指针。
  using Func = void (*)(void*, const void*, const void*, size_t);
  Func fn = &sum<double>;
  double a = 1.0, b = 2.0, c = 0.0;
  fn(&c, &a, &b, 1);
  EXPECT_EQ(c, 3.0);
}

TEST(Math, RoundUpAndLog2Ceil) {
  EXPECT_EQ(roundUp<size_t>(10, 4), size_t(12));
  EXPECT_EQ(roundUp<size_t>(12, 4), size_t(12));
  EXPECT_EQ(log2ceil(0), 0u);
  EXPECT_EQ(log2ceil(1), 0u);
  EXPECT_EQ(log2ceil(2), 1u);
  EXPECT_EQ(log2ceil(5), 3u);
  EXPECT_EQ(log2ceil(8), 3u);
  EXPECT_EQ(log2ceil(9), 4u);
}
