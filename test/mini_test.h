// mini_test: 一个极简的单元测试框架（仿 GoogleTest 的宏风格）。
//
// 之所以不直接依赖 GoogleTest，是为了让项目零外部依赖、离线可构建，
// 同时这个文件本身也足够小，便于阅读。
//
// 特点：
//   - TEST(Suite, Name) 自动注册测试用例
//   - EXPECT_* 失败后继续执行，ASSERT_* 失败后终止当前用例
//   - 断言宏是线程安全的：多线程模拟多个 rank 时可以在子线程中使用
#pragma once

#include <atomic>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace mini_test {

struct TestCase {
  std::string name;
  std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
  static std::vector<TestCase> tests;
  return tests;
}

struct Registrar {
  Registrar(const char* name, void (*fn)()) {
    registry().push_back({name, fn});
  }
};

// ASSERT_* 失败时抛出该异常，由测试主函数捕获。
struct AssertionFailure {};

inline std::atomic<int>& failureCount() {
  static std::atomic<int> count{0};
  return count;
}

inline std::mutex& outputMutex() {
  static std::mutex m;
  return m;
}

inline void reportFailure(const char* file, int line, const std::string& msg) {
  failureCount()++;
  std::lock_guard<std::mutex> guard(outputMutex());
  std::cerr << file << ":" << line << ": Failure\n  " << msg << std::endl;
}

} // namespace mini_test

#define TEST(suite, name)                                          \
  static void suite##_##name##_impl();                             \
  static ::mini_test::Registrar suite##_##name##_registrar(        \
      #suite "." #name, &suite##_##name##_impl);                   \
  static void suite##_##name##_impl()

#define MT_CHECK_(cond, msg, fatal)                                \
  do {                                                             \
    if (!(cond)) {                                                 \
      ::mini_test::reportFailure(__FILE__, __LINE__, (msg));       \
      if (fatal) {                                                 \
        throw ::mini_test::AssertionFailure();                     \
      }                                                            \
    }                                                              \
  } while (0)

#define MT_CMP_(a, b, op, fatal)                                   \
  do {                                                             \
    const auto& mt_a_ = (a);                                       \
    const auto& mt_b_ = (b);                                       \
    if (!(mt_a_ op mt_b_)) {                                       \
      std::ostringstream mt_os_;                                   \
      mt_os_ << "Expected: " #a " " #op " " #b "\n  Actual: "      \
             << mt_a_ << " vs " << mt_b_;                          \
      ::mini_test::reportFailure(__FILE__, __LINE__, mt_os_.str());\
      if (fatal) {                                                 \
        throw ::mini_test::AssertionFailure();                     \
      }                                                            \
    }                                                              \
  } while (0)

#define EXPECT_TRUE(c) MT_CHECK_((c), "Expected true: " #c, false)
#define EXPECT_FALSE(c) MT_CHECK_(!(c), "Expected false: " #c, false)
#define ASSERT_TRUE(c) MT_CHECK_((c), "Expected true: " #c, true)
#define ASSERT_FALSE(c) MT_CHECK_(!(c), "Expected false: " #c, true)

#define EXPECT_EQ(a, b) MT_CMP_(a, b, ==, false)
#define EXPECT_NE(a, b) MT_CMP_(a, b, !=, false)
#define EXPECT_LT(a, b) MT_CMP_(a, b, <, false)
#define EXPECT_LE(a, b) MT_CMP_(a, b, <=, false)
#define EXPECT_GT(a, b) MT_CMP_(a, b, >, false)
#define EXPECT_GE(a, b) MT_CMP_(a, b, >=, false)
#define ASSERT_EQ(a, b) MT_CMP_(a, b, ==, true)
#define ASSERT_NE(a, b) MT_CMP_(a, b, !=, true)
#define ASSERT_GE(a, b) MT_CMP_(a, b, >=, true)

#define EXPECT_THROW(stmt, ExType)                                 \
  do {                                                             \
    bool mt_caught_ = false;                                       \
    try {                                                          \
      stmt;                                                        \
    } catch (const ExType&) {                                      \
      mt_caught_ = true;                                           \
    } catch (...) {                                                \
    }                                                              \
    MT_CHECK_(mt_caught_, "Expected " #stmt " to throw " #ExType,  \
              false);                                              \
  } while (0)

#define EXPECT_NO_THROW(stmt)                                      \
  do {                                                             \
    try {                                                          \
      stmt;                                                        \
    } catch (const std::exception& mt_e_) {                        \
      ::mini_test::reportFailure(__FILE__, __LINE__,               \
          std::string("Unexpected exception: ") + mt_e_.what());   \
    } catch (...) {                                                \
      ::mini_test::reportFailure(__FILE__, __LINE__,               \
          "Unexpected unknown exception");                         \
    }                                                              \
  } while (0)
