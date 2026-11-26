# Step 00：项目骨架

## 目标

- 清理旧的 header-only 原型，建立与 gloo 一致的目录结构
- 建立 CMake 构建：一个静态库 `mini_gloo` + 若干测试可执行文件
- 实现一个极简测试框架 `mini_test`，后续每一步都用它写测试
- 制定整体计划（见 [plan.md](plan.md)）

## 目录结构

```
mini-gloo/
├── CMakeLists.txt          # 顶层：C++17、选项、子目录
├── mini_gloo/              # 对应 gloo/gloo
│   ├── CMakeLists.txt      # 库目标，每步把新 .cc 加入 MINI_GLOO_SRCS
│   ├── common/             # 对应 gloo/common
│   ├── rendezvous/         # 对应 gloo/rendezvous
│   └── transport/tcp/      # 对应 gloo/transport/tcp
├── test/                   # 单元测试（每个模块一个可执行文件）
├── examples/               # 示例程序（Step 13）
├── benchmark/              # 基准测试（Step 13）
└── docs/                   # 计划和每步的设计文档
```

## 设计

### 构建

- 顶层 `CMakeLists.txt` 只负责全局设置：`CMAKE_CXX_STANDARD 17`、默认构建类型、`MINI_GLOO_BUILD_TESTS` 选项。
- `mini_gloo/CMakeLists.txt` 定义静态库。`target_include_directories(... PUBLIC ${PROJECT_SOURCE_DIR})`
  让所有代码统一写 `#include "mini_gloo/xxx.h"`，和 gloo 的 `#include "gloo/xxx.h"` 一致。
- Windows 下提前链接 `ws2_32`，定义 `WIN32_LEAN_AND_MEAN`、`NOMINMAX`（避免 `windows.h` 的 `min/max` 宏污染）。

### 测试框架 mini_test

gloo 使用 GoogleTest。为了零依赖、离线可构建，我们写了一个约 150 行的仿 gtest 框架：

| 组件 | 作用 |
|------|------|
| `TEST(Suite, Name)` | 定义静态函数并通过静态 `Registrar` 对象在 main 之前注册 |
| `EXPECT_*` / `ASSERT_*` | 失败时打印文件行号；ASSERT 抛 `AssertionFailure` 终止当前用例 |
| `failureCount()` | 原子计数器，**线程安全**，因为后续会在多个线程里模拟多个 rank |
| `test_main.cc` | 遍历注册表运行用例，支持按名字子串过滤：`test_store FileStore` |

注册原理（静态初始化）：

```cpp
static void Version_NotEmpty_impl();
static ::mini_test::Registrar Version_NotEmpty_registrar("Version.NotEmpty", &Version_NotEmpty_impl);
static void Version_NotEmpty_impl() { ... }
```

`registry()` 使用函数内静态变量（Meyers 单例），避免不同编译单元静态初始化顺序问题。

### CMake 测试函数

```cmake
mini_gloo_add_test(test_version version_test.cc)
```

它创建可执行文件、链接 `mini_test_main`、注册到 ctest，并设置 120 秒超时（网络测试卡死时能自动失败）。

## 验证

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

## 思考题

1. 为什么 `registry()` 要写成函数内的 static，而不是全局变量？
2. 多个线程同时调用 `EXPECT_EQ` 失败时，如果没有 `outputMutex()` 会出现什么现象？
