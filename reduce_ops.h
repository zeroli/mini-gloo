/**
 * @file reduce_ops.h
 * @brief 归约操作定义
 *
 * 集体通信中的"归约"（Reduce）是指将多个缓冲区的数据
 * 通过某种二元操作合并为一个结果。
 *
 * 常见归约操作：
 *   - SUM: 所有元素求和
 *   - PRODUCT: 所有元素求积
 *   - MAX: 取最大值
 *   - MIN: 取最小值
 *
 * 设计决策：
 *   Gloo 使用函数指针（而非模板 functor）来表示归约操作。
 *   这是为了支持"类型擦除"模式——高层 API 可以存储和传递
 *   归约函数而不需要知道具体的数据类型。
 *
 *   函数签名: void(void* dst, const void* src, size_t count)
 *   语义: dst[i] = op(dst[i], src[i]) for i in [0, count)
 *
 * 在真实 Gloo 中：
 *   - 支持自定义归约函数
 *   - 提供 SIMD 优化的内置实现
 *   - 支持半精度浮点等特殊类型
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>

namespace mini_gloo {

/**
 * @brief 归约函数类型
 *
 * @param dst 目标缓冲区（同时作为第一个操作数和结果输出）
 * @param src 源缓冲区（第二个操作数，只读）
 * @param count 元素个数（不是字节数！）
 *
 * 语义: dst[i] = op(dst[i], src[i]) for each i
 * 注意: 操作是 in-place 的，结果写回 dst
 */
using ReduceFunction = std::function<void(void* dst, const void* src, size_t count)>;

/**
 * @brief 创建求和归约函数
 * @tparam T 数据元素类型
 *
 * 使用示例:
 * @code
 *   auto sumFn = makeSum<float>();
 *   sumFn(dst, src, 1024);  // dst[i] += src[i]
 * @endcode
 */
template <typename T>
ReduceFunction makeSum() {
  return [](void* dst, const void* src, size_t count) {
    T* d = static_cast<T*>(dst);
    const T* s = static_cast<const T*>(src);
    for (size_t i = 0; i < count; i++) {
      d[i] += s[i];
    }
  };
}

/**
 * @brief 创建求积归约函数
 * @tparam T 数据元素类型
 */
template <typename T>
ReduceFunction makeProduct() {
  return [](void* dst, const void* src, size_t count) {
    T* d = static_cast<T*>(dst);
    const T* s = static_cast<const T*>(src);
    for (size_t i = 0; i < count; i++) {
      d[i] *= s[i];
    }
  };
}

/**
 * @brief 创建取最大值归约函数
 * @tparam T 数据元素类型
 */
template <typename T>
ReduceFunction makeMax() {
  return [](void* dst, const void* src, size_t count) {
    T* d = static_cast<T*>(dst);
    const T* s = static_cast<const T*>(src);
    for (size_t i = 0; i < count; i++) {
      d[i] = std::max(d[i], s[i]);
    }
  };
}

/**
 * @brief 创建取最小值归约函数
 * @tparam T 数据元素类型
 */
template <typename T>
ReduceFunction makeMin() {
  return [](void* dst, const void* src, size_t count) {
    T* d = static_cast<T*>(dst);
    const T* s = static_cast<const T*>(src);
    for (size_t i = 0; i < count; i++) {
      d[i] = std::min(d[i], s[i]);
    }
  };
}

}  // namespace mini_gloo
