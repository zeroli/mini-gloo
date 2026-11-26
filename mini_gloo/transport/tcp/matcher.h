// 消息匹配器：把“已发起的 recv”和“已到达的消息”配对。
//
// 在 Step 05 中这部分逻辑直接写在 tcp::Context 里；Step 14 把它抽成独立的类，
// 让 tcp::Context 只负责“创建与持有 Pair”，而匹配逻辑可以脱离网络单独测试。
// （gloo 把类似的簿记放在 transport::Context 基类的 Tally / Mutator 中。）
//
//   pendingRecvs_[slot]      已经发起、还没有收到数据的 recv（按发起顺序排队）
//   unexpected_[rank][slot]  已经收到、还没有对应 recv 的消息（先缓存起来）
//
// 一条消息由 (来源 rank, slot) 决定匹配对象；同一 (rank, slot) 上严格 FIFO。
//
// 锁顺序：Matcher::mutex_ → UnboundBuffer::m_。
#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mini_gloo {
namespace transport {
namespace tcp {

class UnboundBuffer;

class Matcher {
 public:
  explicit Matcher(int size);

  // ---- 供 UnboundBuffer 调用 ----

  // 发起一个 recv：如果已有缓存的匹配消息就立即完成，否则登记为 pending。
  void recvFromAny(UnboundBuffer* buf, uint64_t slot, size_t offset,
                   size_t nbytes, const std::vector<int>& ranks);

  // buffer 析构时撤销它所有尚未匹配的 recv。
  void cancelPendingRecvs(UnboundBuffer* buf);

  // ---- 供 Pair 的接收线程调用 ----

  struct Claim {
    UnboundBuffer* buf = nullptr;
    size_t offset = 0;
    size_t nbytes = 0;
  };

  // 快速路径：消息头到达时，如果已有匹配的 pending recv，就“认领”它，
  // 接收线程随后把负载直接读进用户内存（零拷贝）。
  bool claimPendingRecv(int rank, uint64_t slot, Claim* claim);

  // 慢速路径：负载已读入临时内存。再检查一次 pending recv（期间可能有新的 recv 发起），
  // 有则拷贝过去，否则缓存为 unexpected 消息。
  void deliverOrQueue(int rank, uint64_t slot, std::vector<char>&& data);

  // 与 rank 的连接已关闭（对端关闭或出错）。
  void handlePairClosed(int rank, const std::string& reason);

 private:
  struct PendingRecv {
    UnboundBuffer* buf;
    std::vector<int> ranks;
    size_t offset;
    size_t nbytes;
  };

  struct UnexpectedMessage {
    uint64_t arrival;  // 到达序号，recv-from-any 时选择最早到达的消息
    std::vector<char> data;
  };

  // 以下函数要求调用者持有 mutex_。
  bool allRanksClosed(const std::vector<int>& ranks) const;
  void completeWithData(const PendingRecv& recv, int rank,
                        const std::vector<char>& data);
  // 在 pendingRecvs_[slot] 中找到第一个接受 rank 的 recv，移出并返回。
  bool takePendingRecv(int rank, uint64_t slot, PendingRecv* out);

  std::mutex mutex_;
  std::unordered_map<uint64_t, std::deque<PendingRecv>> pendingRecvs_;
  std::vector<std::unordered_map<uint64_t, std::deque<UnexpectedMessage>>>
      unexpected_;
  std::vector<bool> closed_;
  std::vector<std::string> closeReason_;
  uint64_t nextArrival_ = 0;
};

} // namespace tcp
} // namespace transport
} // namespace mini_gloo
