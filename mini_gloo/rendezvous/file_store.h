// 对应 gloo/rendezvous/file_store.h
//
// 基于共享目录的 Store：每个 key 对应目录下的一个文件。
// 只要多个进程（甚至多台机器，通过 NFS）能访问同一个目录，就能用它完成 rendezvous。
#pragma once

#include <string>
#include <vector>

#include "mini_gloo/rendezvous/store.h"

namespace mini_gloo {
namespace rendezvous {

class FileStore : public Store {
 public:
  // path 必须是一个已存在的目录。
  explicit FileStore(const std::string& path);

  void set(const std::string& key, const std::vector<char>& data) override;

  std::vector<char> get(const std::string& key) override;

  using Store::wait;
  void wait(
      const std::vector<std::string>& keys,
      const std::chrono::milliseconds& timeout) override;

 protected:
  std::string objectPath(const std::string& key) const;
  std::string tmpPath(const std::string& key) const;
  bool check(const std::vector<std::string>& keys) const;

  std::string basePath_;
};

} // namespace rendezvous
} // namespace mini_gloo
