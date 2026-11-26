#include "mini_gloo/rendezvous/hash_store.h"

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"

namespace mini_gloo {
namespace rendezvous {

void HashStore::set(const std::string& key, const std::vector<char>& data) {
  {
    std::lock_guard<std::mutex> lock(m_);
    auto inserted = map_.emplace(key, data).second;
    MG_ENFORCE(inserted, "Key already set: ", key);
  }
  // 唤醒所有等待者，由它们各自检查自己关心的 key 是否已经就绪。
  cv_.notify_all();
}

std::vector<char> HashStore::get(const std::string& key) {
  wait({key});
  std::lock_guard<std::mutex> lock(m_);
  return map_.at(key);
}

bool HashStore::allKeysPresent(const std::vector<std::string>& keys) const {
  for (const auto& key : keys) {
    if (map_.find(key) == map_.end()) {
      return false;
    }
  }
  return true;
}

void HashStore::wait(
    const std::vector<std::string>& keys,
    const std::chrono::milliseconds& timeout) {
  std::unique_lock<std::mutex> lock(m_);
  auto ready = [&] { return allKeysPresent(keys); };
  if (timeout == kNoTimeout) {
    cv_.wait(lock, ready);
    return;
  }
  if (!cv_.wait_for(lock, timeout, ready)) {
    MG_THROW_IO_EXCEPTION("Wait timeout for key(s): ", Join(keys, ", "));
  }
}

} // namespace rendezvous
} // namespace mini_gloo
