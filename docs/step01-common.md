# Step 01：基础设施（错误、日志、断言）

## 目标

实现后续所有模块都会用到的三件小工具：

| 文件 | 对应 gloo | 作用 |
|------|-----------|------|
| `mini_gloo/common/string.h` | `gloo/common/string.h` | `MakeString(...)` 变参拼接字符串 |
| `mini_gloo/common/error.h` | `gloo/common/error.h` | 异常层次 + `MG_THROW*` 宏 + `kNoTimeout` |
| `mini_gloo/common/logging.h/.cc` | `gloo/common/logging.h/.cc` | 日志宏 + `MG_ENFORCE*` 断言宏 |

## 设计

### 1. MakeString：变参模板递归展开

```cpp
template <typename T, typename... Args>
void MakeStringInternal(std::ostringstream& ss, const T& t, const Args&... args) {
  ss << t;                          // 处理第一个参数
  MakeStringInternal(ss, args...);  // 递归处理剩余参数
}
void MakeStringInternal(std::ostringstream&) {}  // 递归终点
```

`MakeString("rank ", 3, " of ", 8)` → `"rank 3 of 8"`。所有错误信息都用它来构造，
因为它可以接受任意可流式输出的类型，而且没有参数时返回空串，正好用于“可选的附加信息”。

### 2. 异常层次

```
std::runtime_error
  └── Exception                    MG_THROW(...)
        ├── InvalidOperationException  MG_THROW_INVALID_OPERATION_EXCEPTION(...)
        └── IoException                MG_THROW_IO_EXCEPTION(...)
std::runtime_error
  └── EnforceNotMet                MG_ENFORCE*(...)
```

gloo 的设计思路：

- **IoException** 表示网络层不可恢复的错误（对端断开、读写失败、**等待超时**）。
  上层（例如 PyTorch）捕获它后通常会销毁整个通信组重建。
- **EnforceNotMet** 表示调用者传入了非法参数（缓冲区大小不匹配、root 越界等），属于编程错误。
  它不继承 `gloo::Exception`，因此 `catch (gloo::Exception&)` 不会吞掉编程错误。
- 所有异常信息都由 `MG_ERROR_MSG` 加上 `[文件:行号]` 前缀，定位问题很方便。

`kNoTimeout = 0ms` 是一个约定：后续的 `waitRecv/waitSend/store.wait` 中，超时为 0 表示无限等待。

### 3. ENFORCE 宏

```cpp
MG_ENFORCE(opts.root >= 0 && opts.root < size, "invalid root ", opts.root);
MG_ENFORCE_EQ(in->size, out->size);
```

实现要点：

- 包在 `do { ... } while (0)` 中，使宏在 `if (...) MG_ENFORCE(...); else ...` 中也表现得像一条语句。
- 二元版本先把两个操作数绑定到 `const auto&`，保证**每个表达式只求值一次**（测试 `BinaryMessageContainsValues` 验证了这一点），
  失败时把实际值打印出来：`[enforce fail at x.cc:12] in->size == out->size. 16 vs 32.`
- 可选的附加信息通过 `MakeString(__VA_ARGS__)` 构造；`__VA_ARGS__` 为空时就是 `MakeString()`，返回空串。
- 与 `assert` 不同，ENFORCE 在 Release 构建下也生效，因为它检查的是用户输入。

### 4. 日志

- 级别：`kError < kWarn < kInfo < kDebug`，环境变量 `MINI_GLOO_LOG_LEVEL` 控制，默认 WARN（与 gloo 的 `GLOO_LOG_LEVEL` 相同）。
- `logLevel()` 用函数内 `static const` 缓存，C++11 起其初始化是线程安全的。
- `logMessage` 先拼接整行再加锁输出，避免多个 rank 线程的日志交错在同一行。
- 枚举值命名为 `kError` 而不是 gloo 的 `ERROR`，因为 Windows 头文件里有名为 `ERROR` 的宏。

## 与 gloo 的差异

- gloo 的 `EnforceNotMet` 支持消息栈 (`msg_stack_`) 和 `GLOO_ENFORCE_THAT` 检查器框架，这里只保留最常用的形式。
- gloo 的日志直接写 `std::cerr`，这里加了互斥锁。

## 测试

`test/common_test.cc`：MakeString/Join、异常信息包含文件名、ENFORCE 成功/失败、二元 ENFORCE 只求值一次。

```bash
ctest --test-dir build -R test_common --output-on-failure
```

## 思考题

1. 如果 `MG_ENFORCE_EQ(a, b)` 直接展开成 `if (!((a) == (b))) throw ...MakeString(a, " vs ", b)`，会有什么问题？
2. 为什么网络超时用 `IoException` 而不是单独的 `TimeoutException`？（提示：从调用者的恢复策略考虑）
