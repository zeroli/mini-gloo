# Step 07：Slot 与规约函数

## 目标

为集合算法准备两件公共工具：

| 文件 | 对应 gloo | 说明 |
|------|-----------|------|
| `types.h/.cc` | `gloo/types.h/.cc` | 各集合操作的 slot 前缀、`Slot::build(prefix, tag)` |
| `math.h` | `gloo/math.h` | 类型擦除的规约函数 `sum/product/max/min`，以及 `roundUp`、`log2ceil` |

## 设计

### 1. 为什么需要 Slot

Step 05 中，消息靠 `(来源 rank, slot)` 匹配。如果两个集合操作并发执行（例如两个线程在同一个 Context 上
同时做 allreduce 和 broadcast），只要它们使用不同的 slot，消息就不会串。

gloo 早期的“老式”算法类在构造时调用 `context->nextSlot()` 申请 slot，要求所有 rank 以**相同顺序**构造算法对象。
新式 API 改成由调用者传 **tag**，再由集合类型前缀和 tag 计算出 slot，不再依赖构造顺序：

```cpp
const auto slot = Slot::build(kAllreduceSlotPrefix, opts.tag);
buf->send(peer, slot);        // 通道 0
buf->send(peer, slot + 1);    // 同一操作内的另一个独立通道
```

### 2. 位布局

```
  63      56 55                    24 23           8 7        0
  +---------+------------------------+--------------+----------+
  | prefix  |        tag (32)        | unused (16)  | delta(8) |
  +---------+------------------------+--------------+----------+
```

- **prefix**：`kGatherSlotPrefix=1 … kAlltoallSlotPrefix=8`，区分集合类型；
- **tag**：调用者指定，区分同类型的并发操作；
- **delta**：集合内部用 `slot + i` 得到最多 256 个独立通道，超出抛异常——防止“借用”到别的 tag 的 slot。

`Slot` 可以隐式转换为 `uint64_t`，所以能直接传给 `send/recv`。我们比 gloo 多加了一个 `operator+(int)`：
否则 `slot + 1` 中的字面量 `1` 是 int，编译器在“`Slot::operator+(uint8_t)`”和“`Slot`→`uint64_t` 后做内置加法”
之间无法决定，GCC 会给出 “ISO C++ says that these are ambiguous” 警告。

### 3. 类型擦除的规约函数

```cpp
template <typename T>
void sum(void* c, const void* a, const void* b, size_t n);   // c[i] = a[i] + b[i]
```

所有规约函数都是同一个签名 `void(void*, const void*, const void*, size_t)`，集合算法内部只保存一个函数对象，
只处理字节偏移和元素个数，从而**不需要模板化**：一份 allreduce 代码支持任意元素类型、任意规约操作。
用户甚至可以传入自定义函数（例如对结构体做规约）。

`c` 允许与 `a` 指向同一块内存（原地规约 `a += b`），环形算法中大量使用这种形式。

### 4. 辅助函数

- `roundUp(value, multiple)`：环形 allreduce 中把 segment 大小向上取整到元素大小的倍数（Step 10）。
- `log2ceil(n)`：二项树广播的轮数（Step 08）。

## 与 gloo 的差异

- 省略 `float16` 类型及其 AVX 优化的 `sum<float16>`。
- 省略老式的就地两参数版本 `sum(T* a, const T* b, n)`。

## 测试

`test/math_test.cc`：slot 位布局、不同集合不冲突、delta 累加与溢出、四种规约函数、原地规约、函数指针形式、`roundUp/log2ceil`。

## 思考题

1. 两个线程在同一个 Context 上都用 tag=0 并发执行 allreduce，会发生什么？应该如何使用 tag？
2. 为什么规约函数用函数指针 + `void*`，而不是让 `allreduce` 成为模板函数？两种做法各有什么代价？
