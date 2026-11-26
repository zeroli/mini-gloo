// 传输层测试的公共工具：在一个进程里用多个线程模拟多个 rank。
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "mini_gloo/transport/context.h"
#include "mini_gloo/transport/device.h"
#include "mini_gloo/transport/tcp/device.h"
#include "test/mini_test.h"

namespace test {

// 在 size 个线程中并行执行 fn(rank)，并等待全部结束。
inline void runRanks(int size, const std::function<void(int)>& fn) {
  std::vector<std::thread> threads;
  for (int rank = 0; rank < size; rank++) {
    threads.emplace_back([&fn, rank] {
      try {
        fn(rank);
      } catch (const mini_test::AssertionFailure&) {
      } catch (const std::exception& e) {
        mini_test::reportFailure(__FILE__, __LINE__,
            std::string("rank ") + std::to_string(rank) + " threw: " + e.what());
      }
    });
  }
  for (auto& t : threads) {
    t.join();
  }
}

// 一组全连接的传输层 Context。
// 析构时在多个线程中并行销毁各个 Context，就像多个进程各自退出一样：
// 优雅关闭需要等待对端也关闭连接，串行销毁会让前面的 Context 一直等待后面的。
struct Mesh {
  std::vector<std::shared_ptr<mini_gloo::transport::Context>> contexts;

  std::shared_ptr<mini_gloo::transport::Context>& operator[](int rank) {
    return contexts[rank];
  }

  ~Mesh() {
    runRanks(static_cast<int>(contexts.size()),
             [this](int rank) { contexts[rank].reset(); });
  }
};

// 手工完成一次“全连接”：
//   1. 每个 rank 为每个对端创建 Pair，记录地址（相当于把地址写进 Store）；
//   2. 每个 rank 在自己的线程里，按对端 rank 升序 connect 所有 Pair。
// Step 06 会把这个流程封装成 connectFullMesh。
inline std::unique_ptr<Mesh> connectAll(
    const std::vector<std::shared_ptr<mini_gloo::transport::Device>>& devices,
    std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
  const int size = static_cast<int>(devices.size());
  auto mesh = std::make_unique<Mesh>();
  std::vector<std::vector<std::vector<char>>> addrs(
      size, std::vector<std::vector<char>>(size));
  for (int i = 0; i < size; i++) {
    mesh->contexts.push_back(devices[i]->createContext(i, size));
    mesh->contexts[i]->setTimeout(timeout);
    for (int j = 0; j < size; j++) {
      if (i != j) {
        addrs[i][j] = mesh->contexts[i]->createPair(j)->address().bytes();
      }
    }
  }
  runRanks(size, [&](int i) {
    for (int j = 0; j < size; j++) {
      if (i != j) {
        mesh->contexts[i]->getPair(j)->connect(addrs[j][i]);
      }
    }
  });
  return mesh;
}

inline std::unique_ptr<Mesh> connectAll(int size) {
  std::vector<std::shared_ptr<mini_gloo::transport::Device>> devices;
  for (int i = 0; i < size; i++) {
    devices.push_back(
        mini_gloo::transport::tcp::CreateDevice(mini_gloo::transport::tcp::attr()));
  }
  return connectAll(devices);
}

} // namespace test
