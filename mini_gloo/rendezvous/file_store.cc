#include "mini_gloo/rendezvous/file_store.h"

#include <filesystem>
#include <fstream>
#include <thread>

#include "mini_gloo/common/error.h"
#include "mini_gloo/common/logging.h"

namespace fs = std::filesystem;

namespace mini_gloo {
namespace rendezvous {

namespace {

// 把 key 编码成合法的文件名。gloo 使用 std::hash，这里使用十六进制编码：
// 结果可读、无冲突，并且与平台、进程无关。
std::string encodeName(const std::string& key) {
  static const char* kHex = "0123456789abcdef";
  std::string out;
  out.reserve(key.size() * 2);
  for (unsigned char c : key) {
    out.push_back(kHex[c >> 4]);
    out.push_back(kHex[c & 0xf]);
  }
  return out;
}

} // namespace

FileStore::FileStore(const std::string& path) {
  std::error_code ec;
  auto abs = fs::canonical(fs::path(path), ec);
  MG_ENFORCE(!ec, "Invalid FileStore path: ", path, " (", ec.message(), ")");
  MG_ENFORCE(fs::is_directory(abs), "FileStore path is not a directory: ", path);
  basePath_ = abs.string();
}

std::string FileStore::objectPath(const std::string& key) const {
  return (fs::path(basePath_) / encodeName(key)).string();
}

std::string FileStore::tmpPath(const std::string& key) const {
  return (fs::path(basePath_) / ("." + encodeName(key) + ".tmp")).string();
}

void FileStore::set(const std::string& key, const std::vector<char>& data) {
  const auto tmp = tmpPath(key);
  const auto path = objectPath(key);
  MG_ENFORCE(!fs::exists(path), "Key already set: ", key);

  // 先写临时文件，再 rename 到最终位置。rename 是原子的，
  // 因此读者要么看不到文件，要么看到完整内容，不会读到写了一半的数据。
  {
    std::ofstream ofs(tmp, std::ios::out | std::ios::binary | std::ios::trunc);
    MG_ENFORCE(ofs.is_open(), "File cannot be created: ", tmp);
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    MG_ENFORCE(ofs.good(), "Failed writing file: ", tmp);
  }
  std::error_code ec;
  const auto deadline = std::chrono::steady_clock::now() + kDefaultTimeout;
  for (;;) {
    fs::rename(tmp, path, ec);
    if (!ec || std::chrono::steady_clock::now() > deadline) {
      break;
    }
    // 同上：刚写完的临时文件可能被短暂占用，稍后重试。
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  MG_ENFORCE(!ec, "rename ", tmp, " -> ", path, ": ", ec.message());
}

std::vector<char> FileStore::get(const std::string& key) {
  wait({key});
  const auto path = objectPath(key);
  // 文件已经存在，但在 Windows 上刚 rename 完成的文件可能被其它程序（如杀毒软件扫描）
  // 短暂独占打开，导致这里打开失败。因此打开失败时稍等重试，而不是立即报错。
  std::ifstream ifs;
  const auto deadline = std::chrono::steady_clock::now() + kDefaultTimeout;
  for (;;) {
    ifs.open(path, std::ios::in | std::ios::binary);
    if (ifs.is_open() || std::chrono::steady_clock::now() > deadline) {
      break;
    }
    ifs.clear();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  MG_ENFORCE(ifs.is_open(), "File cannot be opened: ", path);
  ifs.seekg(0, std::ios::end);
  const auto n = static_cast<size_t>(ifs.tellg());
  std::vector<char> result(n);
  ifs.seekg(0);
  ifs.read(result.data(), static_cast<std::streamsize>(n));
  return result;
}

bool FileStore::check(const std::vector<std::string>& keys) const {
  for (const auto& key : keys) {
    if (!fs::exists(objectPath(key))) {
      return false;
    }
  }
  return true;
}

void FileStore::wait(
    const std::vector<std::string>& keys,
    const std::chrono::milliseconds& timeout) {
  // 与 gloo 一样使用轮询而不是 inotify：inotify 在 NFS 等共享文件系统上不可靠。
  const auto start = std::chrono::steady_clock::now();
  while (!check(keys)) {
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (timeout != kNoTimeout && elapsed > timeout) {
      MG_THROW_IO_EXCEPTION("Wait timeout for key(s): ", Join(keys, ", "));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

} // namespace rendezvous
} // namespace mini_gloo
