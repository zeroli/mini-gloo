// 对应 gloo/rendezvous/hash_store.h
//
// 进程内的 Store：用 unordered_map + 条件变量实现。
// 只能在同一个进程的多个线程之间使用，是单元测试里“多线程模拟多 rank”的基础。
#pragma once

#include <condition_variable>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "mini_gloo/rendezvous/store.h"

namespace mini_gloo {
namespace rendezvous {

class HashStore : public Store {
 public:
  void set(const std::string& key, const std::vector<char>& data) override;

  std::vector<char> get(const std::string& key) override;

  using Store::wait;
  void wait(
      const std::vector<std::string>& keys,
      const std::chrono::milliseconds& timeout) override;

 private:
  // 调用者需持有 m_。
  bool allKeysPresent(const std::vector<std::string>& keys) const;

  std::mutex m_;
  std::condition_variable cv_;
  std::unordered_map<std::string, std::vector<char>> map_;
};

} // namespace rendezvous
} // namespace mini_gloo
