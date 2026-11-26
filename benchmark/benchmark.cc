// Allreduce 基准测试。
//
// 线程模式（默认，单进程内用线程模拟多个 rank）：
//   mini_gloo_benchmark --size 4 [--algorithm ring|ring_simple] [--iters 20]
//                       [--min-bytes 1024] [--max-bytes 67108864]
//
// 进程模式（每个进程一个 rank，所有进程使用同一个空目录做 rendezvous）：
//   mini_gloo_benchmark --rank R --size N --store DIR [--host IP] ...
//
// 输出（rank 0）：
//   algbw = 数据量 / 耗时
//   busbw = algbw * 2(N-1)/N  —— 环形算法中每条链路实际承载的带宽，便于和网卡带宽比较
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "mini_gloo/allreduce.h"
#include "mini_gloo/barrier.h"
#include "mini_gloo/math.h"
#include "mini_gloo/rendezvous/context.h"
#include "mini_gloo/rendezvous/file_store.h"
#include "mini_gloo/rendezvous/hash_store.h"
#include "mini_gloo/transport/tcp/device.h"

using namespace mini_gloo;

namespace {

struct Args {
  int rank = -1;
  int size = 4;
  std::string store;
  std::string host = "127.0.0.1";
  std::string algorithm = "ring";
  int iters = 20;
  size_t minBytes = 1024;
  size_t maxBytes = 64 << 20;
};

Args parseArgs(int argc, char** argv) {
  Args args;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string key = argv[i];
    const std::string value = argv[i + 1];
    if (key == "--rank") {
      args.rank = std::atoi(value.c_str());
    } else if (key == "--size") {
      args.size = std::atoi(value.c_str());
    } else if (key == "--store") {
      args.store = value;
    } else if (key == "--host") {
      args.host = value;
    } else if (key == "--algorithm") {
      args.algorithm = value;
    } else if (key == "--iters") {
      args.iters = std::atoi(value.c_str());
    } else if (key == "--min-bytes") {
      args.minBytes = static_cast<size_t>(std::atoll(value.c_str()));
    } else if (key == "--max-bytes") {
      args.maxBytes = static_cast<size_t>(std::atoll(value.c_str()));
    } else {
      std::cerr << "unknown argument: " << key << std::endl;
      std::exit(2);
    }
  }
  return args;
}

AllreduceOptions::Algorithm parseAlgorithm(const std::string& name) {
  if (name == "ring") {
    return AllreduceOptions::Algorithm::RING;
  }
  if (name == "ring_simple") {
    return AllreduceOptions::Algorithm::RING_SIMPLE;
  }
  std::cerr << "unknown algorithm: " << name << std::endl;
  std::exit(2);
}

void runBenchmark(const std::shared_ptr<Context>& ctx, const Args& args) {
  const auto algorithm = parseAlgorithm(args.algorithm);
  if (ctx->rank == 0) {
    std::printf("# allreduce algorithm=%s ranks=%d iters=%d\n",
                args.algorithm.c_str(), ctx->size, args.iters);
    std::printf("%12s %12s %14s %14s\n", "bytes", "avg(us)", "algbw(GB/s)",
                "busbw(GB/s)");
  }

  for (size_t bytes = args.minBytes; bytes <= args.maxBytes; bytes *= 4) {
    const size_t elements = bytes / sizeof(float);
    std::vector<float> data(elements, 1.0f);
    AllreduceOptions opts(ctx);
    opts.setAlgorithm(algorithm);
    opts.setOutput(data.data(), elements);
    opts.setReduceFunction(&sum<float>);

    // 预热：建立 TCP 窗口、触发内存分配等。
    for (int i = 0; i < 3; i++) {
      allreduce(opts);
    }
    BarrierOptions barrierOpts(ctx);
    barrier(barrierOpts);

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < args.iters; i++) {
      allreduce(opts);
    }
    barrier(barrierOpts);
    const auto end = std::chrono::steady_clock::now();

    if (ctx->rank == 0) {
      const double seconds =
          std::chrono::duration<double>(end - start).count() / args.iters;
      const double algbw = static_cast<double>(elements * sizeof(float)) / seconds / 1e9;
      const double busbw = algbw * 2.0 * (ctx->size - 1) / ctx->size;
      std::printf("%12zu %12.1f %14.3f %14.3f\n", elements * sizeof(float),
                  seconds * 1e6, algbw, busbw);
    }
  }
}

std::shared_ptr<Context> connect(int rank, int size,
                                 std::shared_ptr<rendezvous::Store> store,
                                 const std::string& host) {
  transport::tcp::attr attr;
  attr.hostname = host;
  auto device = transport::tcp::CreateDevice(attr);
  auto ctx = std::make_shared<rendezvous::Context>(rank, size);
  ctx->setTimeout(std::chrono::seconds(60));
  ctx->connectFullMesh(store, device);
  return ctx;
}

} // namespace

int main(int argc, char** argv) {
  const Args args = parseArgs(argc, argv);
  try {
    if (args.rank >= 0) {
      // 进程模式
      if (args.store.empty()) {
        std::cerr << "--store is required in process mode" << std::endl;
        return 2;
      }
      auto store = std::make_shared<rendezvous::FileStore>(args.store);
      auto ctx = connect(args.rank, args.size, store, args.host);
      runBenchmark(ctx, args);
      return 0;
    }

    // 线程模式
    auto store = std::make_shared<rendezvous::HashStore>();
    std::vector<std::thread> threads;
    for (int rank = 0; rank < args.size; rank++) {
      threads.emplace_back([&, rank] {
        try {
          auto ctx = connect(rank, args.size, store, args.host);
          runBenchmark(ctx, args);
        } catch (const std::exception& e) {
          std::cerr << "[rank " << rank << "] error: " << e.what() << std::endl;
          std::exit(1);
        }
      });
    }
    for (auto& t : threads) {
      t.join();
    }
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << std::endl;
    return 1;
  }
}
