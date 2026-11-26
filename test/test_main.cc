// 测试主函数：依次执行所有注册的测试用例。
// 用法：test_xxx [过滤子串]，只运行名字包含该子串的用例。
#include <chrono>
#include <cstring>
#include <exception>
#include <iostream>

#include "test/mini_test.h"

int main(int argc, char** argv) {
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int run = 0;
  int failed = 0;

  for (const auto& test : mini_test::registry()) {
    if (filter != nullptr && test.name.find(filter) == std::string::npos) {
      continue;
    }
    run++;
    std::cout << "[ RUN      ] " << test.name << std::endl;
    const int before = mini_test::failureCount().load();
    const auto start = std::chrono::steady_clock::now();
    try {
      test.fn();
    } catch (const mini_test::AssertionFailure&) {
      // 失败信息已经打印过。
    } catch (const std::exception& e) {
      mini_test::reportFailure(__FILE__, __LINE__,
          std::string("Uncaught exception: ") + e.what());
    } catch (...) {
      mini_test::reportFailure(__FILE__, __LINE__, "Uncaught unknown exception");
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    if (mini_test::failureCount().load() != before) {
      failed++;
      std::cout << "[  FAILED  ] " << test.name << " (" << ms << " ms)"
                << std::endl;
    } else {
      std::cout << "[       OK ] " << test.name << " (" << ms << " ms)"
                << std::endl;
    }
  }

  std::cout << "[==========] " << run << " tests, " << failed << " failed"
            << std::endl;
  return failed == 0 ? 0 : 1;
}
