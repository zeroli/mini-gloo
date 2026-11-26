// 对应 gloo/common/string.h
//
// MakeString 把任意多个可以 operator<< 的参数拼接成一个字符串，
// 是错误信息、日志宏的基础工具。
#pragma once

#include <sstream>
#include <string>
#include <vector>

namespace mini_gloo {

inline void MakeStringInternal(std::ostringstream& /*ss*/) {}

template <typename T, typename... Args>
inline void MakeStringInternal(
    std::ostringstream& ss,
    const T& t,
    const Args&... args) {
  ss << t;
  MakeStringInternal(ss, args...);
}

template <typename... Args>
std::string MakeString(const Args&... args) {
  std::ostringstream ss;
  MakeStringInternal(ss, args...);
  return ss.str();
}

// 把 vector 用分隔符连接起来，例如 Join({1,2,3}, ",") == "1,2,3"。
template <typename T>
std::string Join(const std::vector<T>& v, const std::string& delim = " ") {
  std::ostringstream ss;
  for (size_t i = 0; i < v.size(); i++) {
    if (i > 0) {
      ss << delim;
    }
    ss << v[i];
  }
  return ss.str();
}

} // namespace mini_gloo
