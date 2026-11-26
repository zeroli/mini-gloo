#include "mini_gloo/rendezvous/prefix_store.h"

namespace mini_gloo {
namespace rendezvous {

PrefixStore::PrefixStore(const std::string& prefix, std::shared_ptr<Store> store)
    : prefix_(prefix), store_(std::move(store)) {}

std::string PrefixStore::joinKey(const std::string& key) const {
  return prefix_ + "/" + key;
}

void PrefixStore::set(const std::string& key, const std::vector<char>& data) {
  store_->set(joinKey(key), data);
}

std::vector<char> PrefixStore::get(const std::string& key) {
  return store_->get(joinKey(key));
}

void PrefixStore::wait(
    const std::vector<std::string>& keys,
    const std::chrono::milliseconds& timeout) {
  std::vector<std::string> joined;
  joined.reserve(keys.size());
  for (const auto& key : keys) {
    joined.push_back(joinKey(key));
  }
  store_->wait(joined, timeout);
}

} // namespace rendezvous
} // namespace mini_gloo
