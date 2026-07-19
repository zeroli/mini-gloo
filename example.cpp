/**
 * @file example.cpp
 * @brief 完整使用示例 — 多线程模拟多进程分布式环境
 *
 * 本示例展示如何使用 Mini-Gloo 执行集体通信操作。
 *
 * 由于在单机上模拟分布式环境，我们使用多线程来模拟多个进程：
 *   - 每个线程代表一个 rank（一个虚拟进程）
 *   - 所有线程共享一个 HashStore 进行地址交换
 *   - 使用模拟 TCP 传输（进程内共享队列）
 *
 * 在真实部署中：
 *   - 每个进程独立运行（可能在不同机器上）
 *   - 使用文件系统或 Redis 作为 Store
 *   - 使用真实 TCP/IB 传输
 *
 * 示例内容：
 *   1. Allreduce: 所有 rank 的数据求和
 *   2. Broadcast: rank 0 的数据广播到所有 rank
 *   3. Barrier: 所有 rank 同步
 *   4. Allgather: 收集所有 rank 的数据
 */

#include <cassert>
#include <functional>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>
#include <thread>
#include <vector>

// Mini-Gloo 头文件
#include "allgather_ring.h"
#include "allreduce_ring.h"
#include "barrier.h"
#include "broadcast.h"
#include "context.h"
#include "reduce_ops.h"
#include "store.h"
#include "transport/tcp_transport.h"

using namespace mini_gloo;

/// 线程安全的输出辅助（避免多线程输出交错）
std::mutex printMutex;

void safePrint(const std::string& msg) {
  std::lock_guard<std::mutex> lock(printMutex);
  std::cout << msg << std::endl;
}

/**
 * @brief 每个 rank 的工作函数
 *
 * 这个函数在独立线程中运行，模拟一个分布式进程。
 * 它完整展示了集体通信的典型使用模式。
 */
void workerFunction(int rank, int size, rendezvous::Store& store) {
  std::stringstream ss;

  // ================================================================
  // 第一步：创建传输设备和上下文，建立连接
  // ================================================================
  // 创建模拟 TCP 设备
  auto device = transport::tcp::createDevice();

  // 创建集体通信上下文
  auto context = std::make_shared<Context>(rank, size);

  // 通过 Store 建立全连接
  // 这一步完成后，当前 rank 与所有其他 rank 都有双向通信通道
  context->connectFullMesh(store, device);

  ss.str("");
  ss << "[Rank " << rank << "] 连接建立完成";
  safePrint(ss.str());

  // ================================================================
  // 示例 1: Allreduce (Ring) — 所有 rank 的数据求和
  // ================================================================
  {
    ss.str("");
    ss << "\n[Rank " << rank << "] === 示例 1: Allreduce (Sum) ===";
    safePrint(ss.str());

    // 每个 rank 准备自己的数据
    // rank 0: [1, 2, 3, 4]
    // rank 1: [1, 2, 3, 4]
    // rank 2: [1, 2, 3, 4]
    // ...
    // 期望结果: [size, 2*size, 3*size, 4*size]
    const size_t count = 4;
    std::vector<float> data(count);
    for (size_t i = 0; i < count; i++) {
      data[i] = static_cast<float>(i + 1);  // 每个 rank 的数据相同
    }

    ss.str("");
    ss << "[Rank " << rank << "] Allreduce 输入: [";
    for (size_t i = 0; i < count; i++) {
      if (i > 0) ss << ", ";
      ss << data[i];
    }
    ss << "]";
    safePrint(ss.str());

    // 创建并执行 Ring Allreduce
    AllreduceRing<float> allreduce(context, data.data(), count,
                                   makeSum<float>());
    allreduce.run();

    // 验证结果
    ss.str("");
    ss << "[Rank " << rank << "] Allreduce 结果: [";
    for (size_t i = 0; i < count; i++) {
      if (i > 0) ss << ", ";
      ss << data[i];
      // 每个 rank 贡献 (i+1)，共 size 个 rank
      float expected = static_cast<float>((i + 1) * size);
      assert(std::abs(data[i] - expected) < 1e-6);
    }
    ss << "]";
    safePrint(ss.str());
  }

  // ================================================================
  // 示例 2: Barrier — 全局同步
  // ================================================================
  {
    ss.str("");
    ss << "\n[Rank " << rank << "] === 示例 2: Barrier ===";
    safePrint(ss.str());

    // 所有 rank 等待彼此到达
    Barrier barrier(context);
    barrier.run();

    ss.str("");
    ss << "[Rank " << rank << "] Barrier 通过 ✓";
    safePrint(ss.str());
  }

  // ================================================================
  // 示例 3: Broadcast — root 广播数据
  // ================================================================
  {
    ss.str("");
    ss << "\n[Rank " << rank << "] === 示例 3: Broadcast (root=0) ===";
    safePrint(ss.str());

    const size_t count = 3;
    std::vector<int> data(count, 0);

    const int root = 0;
    if (rank == root) {
      // 只有 root 有有意义的数据
      data = {42, 99, 7};
    }

    ss.str("");
    ss << "[Rank " << rank << "] Broadcast 前: [";
    for (size_t i = 0; i < count; i++) {
      if (i > 0) ss << ", ";
      ss << data[i];
    }
    ss << "]";
    safePrint(ss.str());

    // 执行广播
    Broadcast<int> broadcast(context, data.data(), count, root);
    broadcast.run();

    // 验证：所有 rank 都应该有 root 的数据
    ss.str("");
    ss << "[Rank " << rank << "] Broadcast 后: [";
    for (size_t i = 0; i < count; i++) {
      if (i > 0) ss << ", ";
      ss << data[i];
    }
    ss << "]";
    safePrint(ss.str());

    assert(data[0] == 42 && data[1] == 99 && data[2] == 7);
  }

  // ================================================================
  // 示例 4: Allgather — 收集所有 rank 的数据
  // ================================================================
  {
    ss.str("");
    ss << "\n[Rank " << rank << "] === 示例 4: Allgather ===";
    safePrint(ss.str());

    // 每个 rank 贡献 2 个元素: [rank*10, rank*10+1]
    const size_t perRank = 2;
    std::vector<int> sendBuf = {rank * 10, rank * 10 + 1};
    std::vector<int> recvBuf(perRank * size, 0);

    ss.str("");
    ss << "[Rank " << rank << "] Allgather 输入: [" << sendBuf[0] << ", "
       << sendBuf[1] << "]";
    safePrint(ss.str());

    // 执行 Allgather
    AllgatherRing<int> allgather(context, sendBuf.data(), recvBuf.data(),
                                 perRank);
    allgather.run();

    // 验证：recvBuf 应该包含所有 rank 的数据
    ss.str("");
    ss << "[Rank " << rank << "] Allgather 结果: [";
    for (size_t i = 0; i < recvBuf.size(); i++) {
      if (i > 0) ss << ", ";
      ss << recvBuf[i];
    }
    ss << "]";
    safePrint(ss.str());

    // 验证正确性
    for (int r = 0; r < size; r++) {
      assert(recvBuf[r * perRank] == r * 10);
      assert(recvBuf[r * perRank + 1] == r * 10 + 1);
    }
  }

  // ================================================================
  // 最终同步
  // ================================================================
  {
    Barrier finalBarrier(context);
    finalBarrier.run();

    ss.str("");
    ss << "\n[Rank " << rank << "] 所有测试通过! ✓";
    safePrint(ss.str());
  }
}

/**
 * @brief 主函数 — 启动多线程模拟分布式环境
 *
 * 创建 N 个线程，每个线程扮演一个 rank，
 * 通过共享的 HashStore 交换地址并执行集体操作。
 */
int main() {
  const int numRanks = 4;  // 模拟 4 个进程

  std::cout << "========================================" << std::endl;
  std::cout << " Mini-Gloo 集体通信示例" << std::endl;
  std::cout << " 模拟 " << numRanks << " 个分布式进程" << std::endl;
  std::cout << "========================================" << std::endl;

  // 重置全局通道注册表（确保干净状态）
  transport::tcp::ChannelRegistry::instance().reset();

  // 创建共享 Store（进程内 HashMap，模拟文件系统或 Redis）
  rendezvous::HashStore store;

  // 启动多个线程，每个模拟一个 rank
  std::vector<std::thread> threads;
  for (int rank = 0; rank < numRanks; rank++) {
    threads.emplace_back(workerFunction, rank, numRanks, std::ref(store));
  }

  // 等待所有 rank 完成
  for (auto& t : threads) {
    t.join();
  }

  std::cout << "\n========================================" << std::endl;
  std::cout << " 所有 rank 完成，程序结束" << std::endl;
  std::cout << "========================================" << std::endl;

  return 0;
}
