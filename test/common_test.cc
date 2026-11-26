#include <string>
#include <vector>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/common/string.h"
#include "test/mini_test.h"

using namespace mini_gloo;

TEST(String, MakeString) {
  EXPECT_EQ(MakeString("rank ", 3, " of ", 8), std::string("rank 3 of 8"));
  EXPECT_EQ(MakeString(), std::string(""));
}

TEST(String, Join) {
  EXPECT_EQ(Join(std::vector<int>{1, 2, 3}, ","), std::string("1,2,3"));
  EXPECT_EQ(Join(std::vector<int>{}, ","), std::string(""));
}

TEST(Error, ExceptionHierarchyCarriesLocation) {
  try {
    MG_THROW_IO_EXCEPTION("connection lost to rank ", 2);
  } catch (const Exception& e) {
    const std::string what = e.what();
    EXPECT_TRUE(what.find("common_test.cc") != std::string::npos);
    EXPECT_TRUE(what.find("connection lost to rank 2") != std::string::npos);
    return;
  }
  EXPECT_TRUE(false);
}

TEST(Enforce, PassesAndFails) {
  EXPECT_NO_THROW(MG_ENFORCE(1 + 1 == 2));
  EXPECT_THROW(MG_ENFORCE(1 + 1 == 3, "math is broken"), EnforceNotMet);
  EXPECT_NO_THROW(MG_ENFORCE_EQ(4, 4));
  EXPECT_THROW(MG_ENFORCE_LT(5, 4), EnforceNotMet);
}

TEST(Enforce, BinaryMessageContainsValues) {
  int calls = 0;
  auto next = [&] { return ++calls; };
  try {
    MG_ENFORCE_EQ(next(), 7, "extra info");
  } catch (const EnforceNotMet& e) {
    const std::string what = e.what();
    EXPECT_TRUE(what.find("1 vs 7") != std::string::npos);
    EXPECT_TRUE(what.find("extra info") != std::string::npos);
  }
  // 操作数只能被求值一次。
  EXPECT_EQ(calls, 1);
}
