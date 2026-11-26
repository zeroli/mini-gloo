// 多进程示例：每个进程是一个 rank，通过共享目录（FileStore）完成 rendezvous，
// 然后依次执行 barrier、broadcast、allreduce、allgather、reduce 并校验结果。
//
// 用法：
//   mini_gloo_demo --rank R --size N --store DIR [--host 127.0.0.1] [--elements K]
//
// 所有进程必须使用同一个（空的）DIR。可以用 examples/launch.ps1 或 launch.sh 一键启动。
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

#include "mini_gloo/allgather.h"
#include "mini_gloo/allreduce.h"
#include "mini_gloo/barrier.h"
#include "mini_gloo/broadcast.h"
#include "mini_gloo/math.h"
#include "mini_gloo/reduce.h"
#include "mini_gloo/rendezvous/context.h"
#include "mini_gloo/rendezvous/file_store.h"
#include "mini_gloo/transport/tcp/device.h"

namespace {

struct Args {
  int rank = -1;
  int size = -1;
  std::string store;
  std::string host = "127.0.0.1";
  size_t elements = 1 << 20;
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
    } else if (key == "--elements") {
      args.elements = static_cast<size_t>(std::atoll(value.c_str()));
    }
  }
  if (args.rank < 0 || args.size <= 0 || args.store.empty()) {
    std::cerr << "usage: " << argv[0]
              << " --rank R --size N --store DIR [--host IP] [--elements K]\n";
    std::exit(2);
  }
  return args;
}

bool check(bool ok, int rank, const std::string& what) {
  std::cout << "[rank " << rank << "] " << what << ": " << (ok ? "OK" : "FAILED")
            << std::endl;
  return ok;
}

} // namespace

int main(int argc, char** argv) {
  using namespace mini_gloo;
  const Args args = parseArgs(argc, argv);
  const int rank = args.rank;
  const int size = args.size;

  try {
    // 1. Rendezvous：共享目录作为 Store，TCP Device 监听本机地址。
    auto store = std::make_shared<rendezvous::FileStore>(args.store);
    transport::tcp::attr attr;
    attr.hostname = args.host;
    auto device = transport::tcp::CreateDevice(attr);
    auto context = std::make_shared<rendezvous::Context>(rank, size);
    context->connectFullMesh(store, device);
    std::cout << "[rank " << rank << "] connected via " << device->str() << std::endl;

    bool ok = true;

    // 2. Barrier
    {
      BarrierOptions opts(context);
      barrier(opts);
      ok &= check(true, rank, "barrier");
    }

    // 3. Broadcast：rank 0 广播一段文本。
    {
      char message[64] = {0};
      if (rank == 0) {
        std::strncpy(message, "hello from rank 0", sizeof(message) - 1);
      }
      BroadcastOptions opts(context);
      opts.setRoot(0);
      opts.setOutput(message, sizeof(message));
      broadcast(opts);
      ok &= check(std::string(message) == "hello from rank 0", rank, "broadcast");
    }

    // 4. Allreduce：每个元素是 rank+1，求和后应为 N(N+1)/2。
    {
      std::vector<float> data(args.elements, static_cast<float>(rank + 1));
      AllreduceOptions opts(context);
      opts.setOutput(data.data(), data.size());
      opts.setReduceFunction(&sum<float>);
      allreduce(opts);
      const float expected = size * (size + 1) / 2.0f;
      ok &= check(data.front() == expected && data.back() == expected, rank,
                  "allreduce (" + std::to_string(args.elements) + " floats)");
    }

    // 5. Allgather：收集所有 rank 的编号。
    {
      std::vector<int> ranks(size, -1);
      ranks[rank] = rank;
      AllgatherOptions opts(context);
      opts.setOutput(ranks.data(), ranks.size());
      allgather(opts);
      std::vector<int> expected(size);
      std::iota(expected.begin(), expected.end(), 0);
      ok &= check(ranks == expected, rank, "allgather");
    }

    // 6. Reduce 到最后一个 rank：求最大值。
    {
      int value = rank * 10;
      int result = 0;
      ReduceOptions opts(context);
      opts.setRoot(size - 1);
      opts.setInput(&value, 1);
      opts.setOutput(&result, 1);
      opts.setReduceFunction(&max<int>);
      reduce(opts);
      if (rank == size - 1) {
        ok &= check(result == (size - 1) * 10, rank, "reduce(max)");
      }
    }

    // 退出前再同步一次，保证所有 rank 都完成了校验。
    BarrierOptions opts(context);
    barrier(opts);
    return ok ? 0 : 1;
  } catch (const std::exception& e) {
    std::cerr << "[rank " << rank << "] error: " << e.what() << std::endl;
    return 1;
  }
}
