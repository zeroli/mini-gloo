#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"
#include "mini_gloo/rendezvous/file_store.h"
#include "mini_gloo/rendezvous/hash_store.h"
#include "mini_gloo/rendezvous/prefix_store.h"
#include "test/mini_test.h"

using namespace mini_gloo;
using namespace mini_gloo::rendezvous;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

std::vector<char> bytes(const std::string& s) {
  return std::vector<char>(s.begin(), s.end());
}

std::string str(const std::vector<char>& v) {
  return std::string(v.begin(), v.end());
}

// 为 FileStore 创建一个独立的临时目录，测试结束后删除。
struct TempDir {
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() /
        ("mini_gloo_store_test_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
         "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  fs::path path;
};

// 对任意 Store 实现执行同一组语义测试。
void checkStoreSemantics(Store& store) {
  store.set("a", bytes("hello"));
  EXPECT_EQ(str(store.get("a")), std::string("hello"));

  // 空值和二进制数据。
  store.set("empty", {});
  EXPECT_EQ(store.get("empty").size(), size_t(0));
  std::vector<char> binary = {'\0', '\x01', '\xff', '\n'};
  store.set("bin", binary);
  EXPECT_TRUE(store.get("bin") == binary);

  // 同一 key 不能写两次。
  EXPECT_THROW(store.set("a", bytes("again")), EnforceNotMet);

  // 等待一个之后才被另一个线程写入的 key。
  std::thread writer([&] {
    std::this_thread::sleep_for(50ms);
    store.set("late", bytes("value"));
  });
  store.wait({"a", "late"}, 5000ms);
  EXPECT_EQ(str(store.get("late")), std::string("value"));
  writer.join();

  // 等待永远不会出现的 key：超时抛 IoException。
  EXPECT_THROW(store.wait({"never"}, 50ms), IoException);
}

} // namespace

TEST(HashStore, Semantics) {
  HashStore store;
  checkStoreSemantics(store);
}

TEST(FileStore, Semantics) {
  TempDir dir;
  FileStore store(dir.path.string());
  checkStoreSemantics(store);
}

TEST(FileStore, SharedBetweenInstances) {
  // 两个 FileStore 实例指向同一个目录，模拟两个进程。
  TempDir dir;
  FileStore a(dir.path.string());
  FileStore b(dir.path.string());
  a.set("rank/0", bytes("addr0"));
  EXPECT_EQ(str(b.get("rank/0")), std::string("addr0"));
}

TEST(FileStore, RejectsMissingDirectory) {
  EXPECT_THROW(FileStore("this/path/does/not/exist"), EnforceNotMet);
}

TEST(PrefixStore, Semantics) {
  auto base = std::make_shared<HashStore>();
  PrefixStore store("group", base);
  checkStoreSemantics(store);
}

TEST(PrefixStore, Isolation) {
  auto base = std::make_shared<HashStore>();
  PrefixStore g1("g1", base);
  PrefixStore g2("g2", base);
  g1.set("key", bytes("one"));
  g2.set("key", bytes("two"));
  EXPECT_EQ(str(g1.get("key")), std::string("one"));
  EXPECT_EQ(str(g2.get("key")), std::string("two"));
  EXPECT_EQ(str(base->get("g1/key")), std::string("one"));
}
