#include "mini_gloo/transport/context.h"

#include <string>

#include "mini_gloo/common/logging.h"

namespace mini_gloo {
namespace transport {

Context::Context(int rank, int size) : rank(rank), size(size) {
  pairs_.resize(size);
}

Context::~Context() = default;

std::unique_ptr<Pair>& Context::getPair(int rank) {
  return pairs_.at(rank);
}

void Context::createAndConnectAllPairs(std::shared_ptr<IStore> store) {
  // 1. 创建所有 Pair，把它们的地址按对端 rank 升序拼接后发布。
  std::vector<char> allBytes;
  for (int i = 0; i < size; i++) {
    if (i == rank) {
      continue;
    }
    auto& pair = createPair(i);
    auto bytes = pair->address().bytes();
    allBytes.insert(allBytes.end(), bytes.begin(), bytes.end());
  }
  store->set(std::to_string(rank), allBytes);

  // 2. 按对端 rank 升序依次连接。所有 rank 使用相同的顺序，
  //    保证建连握手不会出现循环等待（见 Step 04 文档）。
  for (int i = 0; i < size; i++) {
    if (i == rank) {
      continue;
    }
    const auto key = std::to_string(i);
    store->wait({key}, getTimeout());
    auto allAddrs = store->get(key);
    getPair(i)->connect(extractAddress(allAddrs, i));
  }
}

std::vector<char> Context::extractAddress(
    const std::vector<char>& allAddrs, int i) const {
  // rank i 发布的地址列表跳过了它自己，所以本 rank 在其中的下标需要调整：
  // 如果本 rank 比 i 大，前面少了一个（i 自己的位置）。
  const int index = rank > i ? rank - 1 : rank;
  const size_t addrSize = allAddrs.size() / (size - 1);
  MG_ENFORCE_EQ(addrSize * (size - 1), allAddrs.size(), "Malformed address list");
  return std::vector<char>(
      allAddrs.begin() + index * addrSize,
      allAddrs.begin() + (index + 1) * addrSize);
}

} // namespace transport
} // namespace mini_gloo
