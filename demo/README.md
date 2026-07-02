# CAF Support Modules Demo

## 概述

本 Demo 演示 CAF 的四个支撑模块：

### 1. libcaf_test — BDD 风格单元测试 (`test_demo.cpp`)

- 使用 `SUITE` / `TEST` 宏定义测试用例
- 使用 `SCENARIO` / `GIVEN` / `WHEN` / `THEN` BDD 风格
- `deterministic` fixture：确定性调度，使测试可重复
- 消息匹配 DSL：`expect` / `allow` / `disallow` / `inject`
- 时间控制：`advance_time` / `dispatch_messages`
- 断言宏：`check_eq` / `check` / `require` / `check_lt` 等

### 2. Telemetry / Metrics (`telemetry_demo.cpp`)

- `metric_registry` 层次化注册
- `counter`：单调递增计数器（inc / inc(amount) / value）
- `gauge`：可升可降的瞬时值（inc / dec / value）
- `histogram`：分布观测直方图（observe / count / sum）
- `timer`：RAII 耗时测量包装器
- `label` 维度聚合（带标签的 metrics family）
- Prometheus collector 导出指标为文本格式

### 3. Logging (`logging_demo.cpp`)

- 新版结构化日志 API：`logger::log(level, component).message(fmt, args...).field(key, value)...send()`
- 日志级别：trace / debug / info / warning / error
- 结构化字段：整数、浮点数、字符串、嵌套字段
- Actor 内部日志：自动关联 actor_id
- 格式化消息

### 4. Intrusive Containers, Policy, Mixin, Meta, Hash

这些模块属于底层基础设施：
- **Intrusive 容器**：`lifo_inbox`（无锁 LIFO 队列）、`linked_list`（侵入式双向链表）
- **Policy 设计**：`event_based_requester`、`blocking_requester` 等策略模板
- **Mixin 模式**：`requester` mixin 为 actor 添加 request API
- **Meta**：编译期类型注解（`handler_list`、`assignable`）
- **Hash**：FNV-1a 和 SHA-1，继承 `save_inspector_base` 可直接对任意可序列化类型计算哈希

## 编译与运行

### 前置条件

- CMake >= 3.19
- C++17 编译器
- Git（用于 FetchContent 拉取 CAF）

### 编译步骤

```bash
cd /root/caf-analysis-output/06-support-modules/demo
mkdir -p build && cd build
cmake ..
cmake --build .
```

### 运行测试

```bash
# 运行 test_demo（全部测试）
./test_demo

# 使用特定测试名筛选
./test_demo -s "echo"    # 运行含 "echo" 的测试
./test_demo -s "check"   # 运行含 "check" 的测试
./test_demo -v5          # 详细输出（最高级别）
./test_demo -r100        # 随机种子
```

### 运行 Telemetry Demo

```bash
./telemetry_demo
```

预期输出：展示 counter/gauge/histogram/timer 的创建、操作和 Prometheus 导出。

### 运行 Logging Demo

```bash
./logging_demo
```

注意：默认情况下 logger 控制台输出未启用。如需查看日志输出，请在二进制文件
所在目录创建 `caf-application.conf`：

```conf
caf {
  logger {
    console {
      verbosity = "debug"
      colored = true
      format = "[%c:%p] %d %m"
    }
  }
}
```

## 预期输出的关键部分

### test_demo

```
[PASS] echo actor reverses strings
[PASS] worker actor processes tasks
[PASS] two actors communicate with request/response
[PASS] time control with deterministic fixture
[PASS] check macros demonstration
[PASS] allow and disallow message checks
```

### telemetry_demo

```
--- [1] Counter 演示 ---
  GET  /api/users  = 15 次
  POST /api/users  = 4 次
  GET  /           = 10 次
...
--- [5] Prometheus ---
  # HELP http_requests_total Total number of HTTP requests
  # TYPE http_requests_total counter
  http_requests_total{method="GET",endpoint="/"} 10
  http_requests_total{method="GET",endpoint="/api/users"} 15
  http_requests_total{method="POST",endpoint="/api/users"} 4
```

### logging_demo

```
  NOTE: To see log output, enable console logging in caf-application.conf
...
--- [3] Nested Structured Fields ---
--- [4] Actor-level Logging ---
```

## 代码文件说明

| 文件 | 模块 | 行数估算 | 关键演示 |
|------|------|----------|----------|
| `test_demo.cpp` | libcaf_test | ~230 | TEST, SCENARIO, GIVEN/WHEN/THEN, deterministic fixture |
| `telemetry_demo.cpp` | Telemetry | ~250 | counter, gauge, histogram, timer, Prometheus |
| `logging_demo.cpp` | Logging | ~200 | entrypoint, field, nested fields, actor logging |
| `CMakeLists.txt` | 构建 | ~40 | FetchContent + 链接 CAF::core / CAF::test |
