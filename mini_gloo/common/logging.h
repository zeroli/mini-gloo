// 对应 gloo/common/logging.h
//
// 提供两类工具：
//   1. 日志宏 MG_ERROR / MG_WARN / MG_INFO / MG_DEBUG，
//      级别由环境变量 MINI_GLOO_LOG_LEVEL 控制（默认 WARN）。
//   2. 断言宏 MG_ENFORCE / MG_ENFORCE_EQ ...，条件不满足时抛 EnforceNotMet。
//      它们用于检查“调用者传入的参数”，所以在 Release 下也会生效。
#pragma once

#include <iostream>
#include <stdexcept>
#include <string>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/string.h"

namespace mini_gloo {

enum class LogLevel {
  kError = 0,
  kWarn = 1,
  kInfo = 2,
  kDebug = 3,
};

// 读取一次环境变量后缓存结果。
LogLevel logLevel();

// 把完整的一行写到 stderr。整行先拼好再一次输出，避免多线程日志交错。
void logMessage(const std::string& line);

class EnforceNotMet : public std::runtime_error {
 public:
  EnforceNotMet(
      const char* file,
      int line,
      const char* condition,
      const std::string& msg);
};

} // namespace mini_gloo

#define MG_LOG_(level, name, ...)                                       \
  do {                                                                  \
    if (::mini_gloo::logLevel() >= (level)) {                           \
      ::mini_gloo::logMessage(::mini_gloo::MakeString(                  \
          "[", __FILE__, ":", __LINE__, "] ", name, " ", __VA_ARGS__)); \
    }                                                                   \
  } while (0)

#define MG_ERROR(...) MG_LOG_(::mini_gloo::LogLevel::kError, "ERROR", __VA_ARGS__)
#define MG_WARN(...) MG_LOG_(::mini_gloo::LogLevel::kWarn, "WARN", __VA_ARGS__)
#define MG_INFO(...) MG_LOG_(::mini_gloo::LogLevel::kInfo, "INFO", __VA_ARGS__)
#define MG_DEBUG(...) MG_LOG_(::mini_gloo::LogLevel::kDebug, "DEBUG", __VA_ARGS__)

#define MG_ENFORCE(condition, ...)                                   \
  do {                                                               \
    if (!(condition)) {                                              \
      throw ::mini_gloo::EnforceNotMet(                              \
          __FILE__, __LINE__, #condition,                            \
          ::mini_gloo::MakeString(__VA_ARGS__));                     \
    }                                                                \
  } while (0)

// 二元比较版本：失败时会把两边的实际值打印出来，便于排查。
// 每个操作数只求值一次。
#define MG_ENFORCE_BINARY_(a, b, op, ...)                            \
  do {                                                               \
    const auto& mg_a_ = (a);                                         \
    const auto& mg_b_ = (b);                                         \
    if (!(mg_a_ op mg_b_)) {                                         \
      throw ::mini_gloo::EnforceNotMet(                              \
          __FILE__, __LINE__, #a " " #op " " #b,                     \
          ::mini_gloo::MakeString(mg_a_, " vs ", mg_b_, ". ",        \
                                  ::mini_gloo::MakeString(__VA_ARGS__))); \
    }                                                                \
  } while (0)

#define MG_ENFORCE_EQ(a, b, ...) MG_ENFORCE_BINARY_(a, b, ==, __VA_ARGS__)
#define MG_ENFORCE_NE(a, b, ...) MG_ENFORCE_BINARY_(a, b, !=, __VA_ARGS__)
#define MG_ENFORCE_LT(a, b, ...) MG_ENFORCE_BINARY_(a, b, <, __VA_ARGS__)
#define MG_ENFORCE_LE(a, b, ...) MG_ENFORCE_BINARY_(a, b, <=, __VA_ARGS__)
#define MG_ENFORCE_GT(a, b, ...) MG_ENFORCE_BINARY_(a, b, >, __VA_ARGS__)
#define MG_ENFORCE_GE(a, b, ...) MG_ENFORCE_BINARY_(a, b, >=, __VA_ARGS__)
