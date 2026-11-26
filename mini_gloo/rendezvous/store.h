// 对应 gloo/rendezvous/store.h
#pragma once

#include <chrono>
#include <string>
#include <vector>

#include "mini_gloo/common/store.h"

namespace mini_gloo {
namespace rendezvous {

class Store : public IStore {
 public:
  static constexpr std::chrono::milliseconds kDefaultTimeout =
      std::chrono::seconds(30);

  ~Store() override = default;

  using IStore::wait;

  // 使用默认超时的便捷重载。
  void wait(const std::vector<std::string>& keys) {
    wait(keys, kDefaultTimeout);
  }
};

} // namespace rendezvous
} // namespace mini_gloo
