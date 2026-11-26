// 对应 gloo/common/error.h
//
// mini-gloo 的异常层次（与 gloo 保持一致）：
//
//   std::runtime_error
//     └── Exception                     所有运行时错误的基类
//           ├── InvalidOperationException  API 用法错误（例如 Store 不支持某操作）
//           └── IoException                 不可恢复的 IO 错误（断连、超时）
//
// 注意：参数检查失败使用 logging.h 中的 EnforceNotMet，它不属于这个层次。
#pragma once

#include <chrono>
#include <stdexcept>
#include <string>

#include "mini_gloo/common/string.h"

// 生成带 "[文件:行号]" 前缀的错误信息。
#define MG_ERROR_MSG(...) \
  ::mini_gloo::MakeString("[", __FILE__, ":", __LINE__, "] ", __VA_ARGS__)

namespace mini_gloo {

// 表示“不设超时”。gloo 中同名常量的值也是 0。
const std::chrono::milliseconds kNoTimeout = std::chrono::milliseconds::zero();

struct Exception : public std::runtime_error {
  explicit Exception(const std::string& msg) : std::runtime_error(msg) {}
};

struct InvalidOperationException : public Exception {
  explicit InvalidOperationException(const std::string& msg)
      : Exception(msg) {}
};

struct IoException : public Exception {
  explicit IoException(const std::string& msg) : Exception(msg) {}
};

} // namespace mini_gloo

#define MG_THROW(...) throw ::mini_gloo::Exception(MG_ERROR_MSG(__VA_ARGS__))

#define MG_THROW_INVALID_OPERATION_EXCEPTION(...) \
  throw ::mini_gloo::InvalidOperationException(MG_ERROR_MSG(__VA_ARGS__))

#define MG_THROW_IO_EXCEPTION(...) \
  throw ::mini_gloo::IoException(MG_ERROR_MSG(__VA_ARGS__))
