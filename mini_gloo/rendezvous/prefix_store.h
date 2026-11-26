// 对应 gloo/rendezvous/prefix_store.h
//
// 装饰器模式：给所有 key 加上 "prefix/" 前缀后转发给底层 Store。
// 用途：多个通信组（或同一程序多次初始化）共用一个 Store 时互不干扰。
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "mini_gloo/rendezvous/store.h"

namespace mini_gloo {
namespace rendezvous {

class PrefixStore : public Store {
 public:
  PrefixStore(const std::string& prefix, std::shared_ptr<Store> store);

  void set(const std::string& key, const std::vector<char>& data) override;

  std::vector<char> get(const std::string& key) override;

  using Store::wait;
  void wait(
      const std::vector<std::string>& keys,
      const std::chrono::milliseconds& timeout) override;

 protected:
  std::string joinKey(const std::string& key) const;

  const std::string prefix_;
  std::shared_ptr<Store> store_;
};

} // namespace rendezvous
} // namespace mini_gloo
