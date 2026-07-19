/**
 * @file store.h
 * @brief 集合点 Store 抽象与实现
 *
 * Store 是 Gloo 的"集合点"（Rendezvous）机制的核心。
 *
 * 问题背景：
 *   在分布式系统启动时，各进程互不知道彼此的网络地址。
 *   需要一个所有进程都能访问的共享存储来交换地址信息。
 *
 * 设计思路：
 *   - 定义简单的 key-value 接口（set/get/wait）
 *   - 不同实现适用于不同部署场景：
 *     - FileStore：通过共享文件系统交换（适合单机多进程）
 *     - RedisStore：通过 Redis 交换（适合分布式集群）
 *     - HashStore：进程内 HashMap（适合多线程测试）
 *
 * 在真实 Gloo 中的使用流程：
 *   1. 每个 rank 将自己的传输地址写入 Store:
 *      store.set("rank/0/address", myAddr.serialize())
 *   2. 每个 rank 等待并读取其他 rank 的地址:
 *      addr = store.get("rank/1/address")
 *   3. 用获取的地址建立 Pair 连接
 *
 * PrefixStore 包装器：
 *   多个集体通信组可以共用一个底层 Store，
 *   通过前缀区分不同组的 key 命名空间。
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace mini_gloo {
namespace rendezvous {

/**
 * @class Store
 * @brief 集合点存储的抽象接口
 *
 * 所有 Store 实现必须是线程安全的，因为多个 rank
 * （可能是不同线程或进程）会并发访问。
 */
class Store {
 public:
  virtual ~Store() = default;

  /**
   * @brief 存储一个 key-value 对
   * @param key 键名
   * @param value 值（二进制安全）
   */
  virtual void set(const std::string& key,
                   const std::vector<char>& value) = 0;

  /**
   * @brief 获取一个 key 的值
   * @param key 键名
   * @return 对应的值
   * @throws 如果 key 不存在，行为由实现决定（阻塞等待或抛异常）
   */
  virtual std::vector<char> get(const std::string& key) = 0;

  /**
   * @brief 等待一组 key 全部可用
   * @param keys 需要等待的键列表
   *
   * 阻塞直到所有指定的 key 都已被 set。
   * 这是同步原语：确保所有进程都完成了地址发布。
   */
  virtual void wait(const std::vector<std::string>& keys) = 0;
};

/**
 * @class HashStore
 * @brief 基于进程内 HashMap 的 Store 实现
 *
 * 适用于单进程多线程的测试环境。
 * 所有线程共享同一个 map，通过 mutex 保证线程安全。
 * wait() 使用 condition_variable 实现阻塞等待。
 *
 * 在真实 Gloo 中，这个实现主要用于单元测试。
 * 生产环境使用 FileStore 或 TCPStore。
 */
class HashStore : public Store {
 public:
  void set(const std::string& key, const std::vector<char>& value) override {
    std::lock_guard<std::mutex> lock(mutex_);
    map_[key] = value;
    // 通知所有等待者：有新的 key 可用了
    cv_.notify_all();
  }

  std::vector<char> get(const std::string& key) override {
    std::unique_lock<std::mutex> lock(mutex_);
    // 等待直到 key 存在
    cv_.wait(lock, [&]() { return map_.find(key) != map_.end(); });
    return map_[key];
  }

  void wait(const std::vector<std::string>& keys) override {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [&]() {
      for (const auto& key : keys) {
        if (map_.find(key) == map_.end()) {
          return false;
        }
      }
      return true;
    });
  }

 private:
  std::mutex mutex_;
  std::condition_variable cv_;
  std::map<std::string, std::vector<char>> map_;
};

/**
 * @class PrefixStore
 * @brief 带前缀的 Store 包装器
 *
 * 在不同的集体通信组之间隔离 key 空间。
 * 例如：
 *   - 组 A 使用 PrefixStore("groupA", baseStore)
 *   - 组 B 使用 PrefixStore("groupB", baseStore)
 *   - 两组的 "rank/0/address" 不会冲突
 *
 * 实际存储的 key 为 "{prefix}/{originalKey}"
 */
class PrefixStore : public Store {
 public:
  PrefixStore(const std::string& prefix, Store& baseStore)
      : prefix_(prefix), baseStore_(baseStore) {}

  void set(const std::string& key, const std::vector<char>& value) override {
    baseStore_.set(prefixedKey(key), value);
  }

  std::vector<char> get(const std::string& key) override {
    return baseStore_.get(prefixedKey(key));
  }

  void wait(const std::vector<std::string>& keys) override {
    std::vector<std::string> prefixedKeys;
    prefixedKeys.reserve(keys.size());
    for (const auto& key : keys) {
      prefixedKeys.push_back(prefixedKey(key));
    }
    baseStore_.wait(prefixedKeys);
  }

 private:
  std::string prefixedKey(const std::string& key) const {
    return prefix_ + "/" + key;
  }

  std::string prefix_;
  Store& baseStore_;
};

}  // namespace rendezvous
}  // namespace mini_gloo
