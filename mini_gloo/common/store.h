// 对应 gloo/common/store.h
//
// IStore 是传输层看到的最小 KV 存储接口。把它放在 common/ 下（而不是 rendezvous/），
// 是为了让 transport 层只依赖这个抽象接口，而不依赖 rendezvous 的具体实现。
#pragma once

#include <chrono>
#include <string>
#include <vector>

namespace mini_gloo {

class IStore {
 public:
  virtual ~IStore() = default;

  // 写入 key。同一个 key 只允许写一次（rendezvous 中每个 key 只由一个 rank 写）。
  virtual void set(const std::string& key, const std::vector<char>& data) = 0;

  // 读取 key；如果 key 还不存在，会阻塞等待（使用默认超时）。
  virtual std::vector<char> get(const std::string& key) = 0;

  // 阻塞直到所有 key 都存在；超时抛 IoException。timeout == kNoTimeout 表示无限等待。
  virtual void wait(
      const std::vector<std::string>& keys,
      const std::chrono::milliseconds& timeout) = 0;
};

} // namespace mini_gloo
