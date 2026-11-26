#include <string>

#include "mini_gloo/version.h"
#include "test/mini_test.h"

TEST(Version, NotEmpty) {
  EXPECT_EQ(std::string(mini_gloo::version()), std::string("0.1.0"));
}
