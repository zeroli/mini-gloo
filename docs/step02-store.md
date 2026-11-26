# Step 02：Rendezvous Store

## 目标

在任何网络连接建立之前，N 个进程需要一个“公告板”来交换各自的监听地址，这就是 rendezvous（集合点）。
gloo 把公告板抽象成一个极简的 KV 存储 `Store`。本步实现：

| 文件 | 对应 gloo | 说明 |
|------|-----------|------|
| `common/store.h` | `gloo/common/store.h` | `IStore` 接口：set / get / wait |
| `rendezvous/store.h` | `gloo/rendezvous/store.h` | `Store` 基类，默认超时 30s |
| `rendezvous/hash_store.*` | `gloo/rendezvous/hash_store.*` | 进程内 map + 条件变量（多线程测试用） |
| `rendezvous/file_store.*` | `gloo/rendezvous/file_store.*` | 共享目录，每个 key 一个文件（多进程用） |
| `rendezvous/prefix_store.*` | `gloo/rendezvous/prefix_store.*` | 给 key 加前缀的装饰器 |

## 设计

### 1. 接口语义

```cpp
class IStore {
  virtual void set(const std::string& key, const std::vector<char>& data) = 0;
  virtual std::vector<char> get(const std::string& key) = 0;   // 不存在则阻塞等待
  virtual void wait(const std::vector<std::string>& keys,
                    const std::chrono::milliseconds& timeout) = 0;  // 超时抛 IoException
};
```

为什么只需要这么少的操作？因为 rendezvous 的模式非常固定：

```
rank i:  set("i", 我的所有地址)   →   对每个 j≠i: wait("j"); get("j")
```

每个 key 只被一个 rank 写一次，其它 rank 只读。因此 Store 不需要 CAS、删除等复杂操作，
**“写一次 + 阻塞读”** 就够了。（gloo 后来加了 `multi_get/append/add` 等 v2 API 做优化，这里省略。）

### 2. 为什么 IStore 在 common/ 而不是 rendezvous/？

依赖方向：`transport` → `IStore` ← `rendezvous::Store`。传输层的 `Context::createAndConnectAllPairs(store)`
（Step 06）需要用到 store，但传输层不应该依赖 rendezvous 的具体实现，所以把接口下沉到 common。

### 3. HashStore

```
set:  lock → map.emplace → unlock → cv.notify_all()
wait: lock → cv.wait_for(lock, timeout, [&]{ 所有 key 都在 map 里 })
```

- 条件变量的谓词版本 `wait_for(lock, timeout, pred)` 自动处理虚假唤醒。
- `notify_all` 而非 `notify_one`：不同等待者关心不同的 key，只唤醒一个可能唤醒错人。

### 4. FileStore

```
set(key):  写 <dir>/.<hex(key)>.tmp  →  rename 为 <dir>/<hex(key)>
wait(keys): 每 10ms 轮询文件是否存在
```

- **原子发布**：rename 在同一文件系统内是原子的，读者不会看到写了一半的文件。这是“先写临时文件再改名”的经典技巧。
- **轮询而非 inotify**：gloo 注释里写明 inotify 在 NFS 等共享文件系统上不可靠，而 FileStore 的典型用途正是多机共享 NFS 目录。
- key 编码：gloo 用 `std::hash`，我们用十六进制编码（可逆、无冲突、跨平台确定）。
- 使用 C++17 `std::filesystem`，避免 `realpath/_fullpath`、`open/_open` 的平台分支。

### 5. PrefixStore（装饰器模式）

`PrefixStore("group1", base).set("0", v)` 等价于 `base.set("group1/0", v)`。
PyTorch 中有同样思路的 `c10d::PrefixStore`（它是 PyTorch 自己的实现，包装的是 `TCPStore` 等 c10d Store，而不是 gloo 的这个类），
用来在同一个 Store 上为多个进程组隔离 key。

## 与 gloo 的差异

- 省略 RedisStore 和 v2 API（multi_get/multi_set/append/add）。
- gloo 的 `HashStore::get` 在 key 不存在时直接返回空 vector，这里改为阻塞等待，和 FileStore 行为保持一致，
  这样调用者不必关心底层是哪种 Store。

## 测试

`test/store_test.cc` 用同一个 `checkStoreSemantics(Store&)` 函数测试三种实现：基本读写、空值/二进制值、
重复写入报错、跨线程等待晚到的 key、超时抛 `IoException`；另外测试 FileStore 两个实例共享目录、PrefixStore 的隔离性。

## 思考题

1. FileStore 的 `set` 中“检查文件不存在 → 写入 → rename”不是原子的，两个进程同时 set 同一个 key 会怎样？
2. 如果 HashStore 在持锁状态下调用 `notify_all()`，正确性有影响吗？性能呢？
