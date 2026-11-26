#include "mini_gloo/common/logging.h"

#include <cstdlib>
#include <cstring>
#include <mutex>

namespace mini_gloo {

namespace {

LogLevel parseLogLevel() {
  const char* level = std::getenv("MINI_GLOO_LOG_LEVEL");
  if (level == nullptr) {
    return LogLevel::kWarn;
  }
  if (std::strcmp(level, "DEBUG") == 0) {
    return LogLevel::kDebug;
  }
  if (std::strcmp(level, "INFO") == 0) {
    return LogLevel::kInfo;
  }
  if (std::strcmp(level, "WARN") == 0) {
    return LogLevel::kWarn;
  }
  return LogLevel::kError;
}

} // namespace

LogLevel logLevel() {
  // C++11 保证函数内静态变量的初始化是线程安全的。
  static const LogLevel level = parseLogLevel();
  return level;
}

void logMessage(const std::string& line) {
  static std::mutex m;
  std::lock_guard<std::mutex> guard(m);
  std::cerr << line << std::endl;
}

EnforceNotMet::EnforceNotMet(
    const char* file,
    int line,
    const char* condition,
    const std::string& msg)
    : std::runtime_error(MakeString(
          "[enforce fail at ", file, ":", line, "] ", condition, ". ", msg)) {}

} // namespace mini_gloo
