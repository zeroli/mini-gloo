// 对应 gloo/math.h
//
// 规约函数采用“类型擦除”的统一签名：
//
//   void fn(void* c, const void* a, const void* b, size_t n);   // c[i] = a[i] op b[i]
//
// 集合算法只处理字节和元素个数，不需要模板化；具体类型由用户在 Options 中选择，
// 例如 opts.setReduceFunction(mini_gloo::sum<float>)。c 允许与 a 相同（原地规约）。
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace mini_gloo {

template <typename T>
void sum(void* c_, const void* a_, const void* b_, size_t n) {
  T* c = static_cast<T*>(c_);
  const T* a = static_cast<const T*>(a_);
  const T* b = static_cast<const T*>(b_);
  for (size_t i = 0; i < n; i++) {
    c[i] = a[i] + b[i];
  }
}

template <typename T>
void product(void* c_, const void* a_, const void* b_, size_t n) {
  T* c = static_cast<T*>(c_);
  const T* a = static_cast<const T*>(a_);
  const T* b = static_cast<const T*>(b_);
  for (size_t i = 0; i < n; i++) {
    c[i] = a[i] * b[i];
  }
}

template <typename T>
void max(void* c_, const void* a_, const void* b_, size_t n) {
  T* c = static_cast<T*>(c_);
  const T* a = static_cast<const T*>(a_);
  const T* b = static_cast<const T*>(b_);
  for (size_t i = 0; i < n; i++) {
    c[i] = std::max(a[i], b[i]);
  }
}

template <typename T>
void min(void* c_, const void* a_, const void* b_, size_t n) {
  T* c = static_cast<T*>(c_);
  const T* a = static_cast<const T*>(a_);
  const T* b = static_cast<const T*>(b_);
  for (size_t i = 0; i < n; i++) {
    c[i] = std::min(a[i], b[i]);
  }
}

// 把 value 向上取整到 multiple 的倍数。
template <typename T>
T roundUp(T value, T multiple) {
  T remainder = value % multiple;
  if (remainder == 0) {
    return value;
  }
  return value + multiple - remainder;
}

// ceil(log2(value))，value <= 1 时为 0。例如 log2ceil(5) == 3。
inline uint32_t log2ceil(uint32_t value) {
  uint32_t dim = 0;
  for (uint64_t size = 1; size < value; ++dim, size <<= 1) {
  }
  return dim;
}

} // namespace mini_gloo
