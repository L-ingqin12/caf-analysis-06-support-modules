# Analysis 06: Supporting Modules — libcaf_test, Intrusive, Telemetry, Logging, Policy, Meta, Mixin, Hash

**Date:** 2000-01-01
**Scope:** `libcaf_test`, `libcaf_core/caf/{intrusive,telemetry,log,policy,meta,mixin,hash}/`

---

## 1. libcaf_test — 测试框架

### 1.1 核心设计：BDD 风格的测试 DSL

libcaf_test 实现了一个**行为驱动开发 (BDD) 风格的测试框架**，通过 C++ 宏和 RAII 作用域机制模拟 Given-When-Then 语义。其核心设计围绕以下结构：

- **`runnable`** (`libcaf_test/caf/test/runnable.hpp:93`): 所有测试用例的基类。提供 `check_eq`, `check_lt`, `require_eq`, `fail` 等断言方法，以及 metric-aware 的检查 (`check_metric_eq`, `require_metric_gt` 等)。
- **`block`** (`libcaf_test/caf/test/block.hpp:21`): 测试逻辑的树形节点基类，支持嵌套构建测试结构。通过 `enter()`/`leave()` 管理生命周期。
- **`context`** (`libcaf_test/caf/test/context.hpp:23`): 测试执行上下文，存储所有 step、调用栈和参数映射。每个 `block` 通过 `context` 通信。
- **`scope`** (`libcaf_test/caf/test/scope.hpp:14`): RAII 作用域，通过 `operator bool()` 和 `leave()` 控制测试分支的执行。

### 1.2 宏体系与注册机制

测试用例通过宏注册到全局 registry：

```cpp
// libcaf_test/caf/test/test.hpp:44-57
#define TEST(description)                                                      \
  namespace {                                                                  \
  struct CAF_PP_UNIFYN(caf_test_)                                              \
    : caf::test::runnable, caf_test_case_auto_fixture {                        \
    using super = caf::test::runnable;                                         \
    using super::super;                                                        \
    void run_next_test_branch_impl() override;                                 \
    static ptrdiff_t register_id;                                              \
  };                                                                           \
  ptrdiff_t CAF_PP_UNIFYN(caf_test_)::register_id                              \
    = caf::test::registry::add<CAF_PP_UNIFYN(caf_test_)>(                      \
      caf_test_suite_name, description, caf::test::block_type::test);          \
  }                                                                            \
  void CAF_PP_UNIFYN(caf_test_)::run_next_test_branch_impl()
```

- 每次 `TEST(...)` 或 `SCENARIO(...)` 创建一个匿名的 `runnable` 子类，**静态注册**到 `registry`。
- `registry` (`libcaf_test/caf/test/registry.hpp:23`) 维护一个**工厂链表** (`factory* head_`)，每个工厂可以创建对应测试的 `runnable` 实例。
- `SUITE(name)`/`WITH_FIXTURE(name)` (`libcaf_test/caf/test/suite.hpp:21-33`) 通过命名空间和 using 声明注入 `caf_test_suite_name` 和 `caf_test_case_auto_fixture`。

### 1.3 分支选择与执行

测试框架支持**多分支执行**（类似参数化测试和情景测试）：

```cpp
// libcaf_test/caf/test/scenario.hpp:49-55
#define GIVEN(description)                                                     \
  for (auto given_scope                                                        \
       = this->current_block().get_given(__COUNTER__, description)->commit();  \
       given_scope; given_scope.leave())
```

- 每个 `GIVEN`/`WHEN`/`THEN` 宏使用 `__COUNTER__` 生成唯一 ID，通过 `for` 循环的初始化/条件/递增三阶段模拟作用域。
- `context::active()` 通过 `unwind_stack.empty()` 判断测试是否仍在活跃状态。
- `context::on_enter`/`on_leave` 维护 `call_stack` 和 `path`，确保每条执行路径被精确追踪。

### 1.4 Actor 单元测试：deterministic fixture

最重要的测试工具是 `deterministic` fixture (`libcaf_test/caf/test/fixture/deterministic.hpp:32`)，它实现了**确定性调度**，使 actor 测试可预测、可重复：

```cpp
// 关键组件：
// 1. deterministic_mailbox        — 全局统一邮箱（global_mailbox）
// 2. deterministic_mailbox_factory— 为所有 actor 注入确定性邮箱
// 3. deterministic_scheduler      — 空操作调度器（不真正调度）
// 4. deterministic_actor_clock    — 手动控制的时钟
// 5. deterministic_actor_system   — 集成的确定性 actor 系统实现
```

**测试 DSL 方法**:

| 方法 | 作用 |
|------|------|
| `expect<Types...>().from(src).with(args...).to(dst)` | 期望目标 actor 的下一条消息匹配 |
| `allow<Types...>().to(dst)` | 允许但不强制匹配 |
| `disallow<Types...>().to(dst)` | 断言消息不存在 |
| `prepone<Types...>().to(dst)` | 将匹配消息移到队列前端 |
| `inject(values...).from(src).to(dst)` | 注入消息并立即 expect |
| `dispatch_message()` | 调度一条消息 |
| `dispatch_messages()` | 调度所有待处理消息 |
| `advance_time(duration)` | 推进时钟，触发到期定时器 |
| `trigger_timeout()` | 触发下一个定时器 |

**确定性原理**：

```cpp
// 全局邮箱将所有 actor 的消息集中存储
class global_mailbox {
  struct entry {
    intrusive_ptr<local_actor> receiver;
    mailbox_element_ptr element;
  };
  using entry_list = std::list<entry>;
  entry_list entries;
};

// deterministic_mailbox::push_back 不放入 actor 私有邮箱，而是进入全局邮箱
intrusive::inbox_result push_back(mailbox_element_ptr ptr) override {
  if (closed_) { /* bounce */ return queue_closed; }
  global_->entries.emplace_back(strong_owner_ptr(), std::move(ptr));
  return inbox_result::success;  // 始终返回 success 而非 unblocked_reader
}
// (libcaf_test/caf/test/fixture/deterministic.cpp:265-276)
```

### 1.5 完整测试示例

```cpp
// 基于 deterministic fixture 的 actor 测试
#include <caf/test/fixture/deterministic.hpp>
#include <caf/test/test.hpp>

#define TEST_SUITE("my_actor_tests")

struct my_fixture : caf::test::fixture::deterministic {
  // fixture 自动提供 sys (actor_system) 和 cfg (actor_system_config)
};

WITH_FIXTURE(my_fixture)

TEST("actor responds to ping") {
  auto actor = sys.spawn([](caf::event_based_actor* self) -> caf::behavior {
    return {
      [](const std::string& ping) -> std::string {
        return "pong";
      },
    };
  });
  // 注入消息
  inject("ping").to(actor);
  // 验证响应
  expect<std::string>().to(actor);
  // 推进时间
  advance_time(std::chrono::seconds(1));
}
```

---

## 2. Intrusive 容器 — 无锁数据结构

### 2.1 为什么需要侵入式容器

CAF 的核心消息传递是**高性能、无锁**的。标准容器（如 `std::list`）有以下问题：
- 需要额外的内存分配（节点由容器管理，而非对象自身持有 next/prev 指针）
- 不支持原子操作（不能做 lock-free push/pop）
- 增加缓存未命中

侵入式容器通过**要求数据对象自身包含 next 指针**来消除额外分配。CAF 的侵入式基类是：

```cpp
// libcaf_core/caf/intrusive/singly_linked.hpp:12-37
template <class T>
struct singly_linked {
  using node_pointer = singly_linked<T>*;
  singly_linked() noexcept = default;
  node_pointer next = nullptr;  // 侵入式指针，嵌入到 T 中
};
```

任何需要进入侵入式容器的类型，必须继承 `singly_linked<T>` 或提供 `next` 成员。

### 2.2 容器层次

| 容器 | 文件 | 说明 |
|------|------|------|
| `singly_linked<T>` | `singly_linked.hpp` | 侵入式基类，包含 `next` 指针 |
| `linked_list<T>` | `linked_list.hpp` | 带头尾哑结点的双向侵入式链表 |
| `lifo_inbox<T>` | `lifo_inbox.hpp` | **无锁** LIFO 队列（单消费者/多生产者） |
| `lifo_uptr_queue<T>` | `lifo_uptr_queue.hpp` | 基于 `unique_ptr` 的 LIFO 队列（非无锁） |
| `stack<T>` | `stack.hpp` | 简单的侵入式栈（非线程安全） |

### 2.3 lifo_inbox — 无锁实现的精妙之处

`lifo_inbox` 是 CAF 中**最重要的无锁数据结构**，用于 actor 的邮箱。它的 `push_front` 是无锁的：

```cpp
// libcaf_core/caf/intrusive/lifo_inbox.hpp:46-63
inbox_result push_front(pointer new_element) noexcept {
  pointer e = stack_.load();
  auto eof = stack_closed_tag();
  auto blk = reader_blocked_tag();
  while (e != eof) {
    new_element->next = e != blk ? e : nullptr;
    if (stack_.compare_exchange_strong(e, new_element))
      return e == reader_blocked_tag() ? inbox_result::unblocked_reader
                                       : inbox_result::success;
  }
  deleter_type d;
  d(new_element);
  return inbox_result::queue_closed;
}
```

**关键设计点**:
1. **三状态原子指针**：`stack_` 可以是三种值之一：
   - `stack_empty_tag()` = `nullptr` — 队列为空
   - `reader_blocked_tag()` = `this` 指针 — 读者在等待
   - `stack_closed_tag()` = `this + 1` — 队列已关闭
   - 其他值 — 指向实际节点的指针

2. **无锁的 `compare_exchange_strong` 循环**：多生产者同时 push 时，CAS 确保只有一个成功。
3. **`inbox_result` 枚举** (`inbox_result.hpp:14-26`)：`success`/`unblocked_reader`/`queue_closed` 三个返回值指导调度器是否需要唤醒 actor。
4. **`take_head` 仅供读者（actor 自身）调用**，无需同步。

### 2.4 linked_list 的实现特点

```cpp
// libcaf_core/caf/intrusive/linked_list.hpp:18-287
template <class T>
class linked_list {
  node_type head_{&tail_};  // 哑头结点，next 指向第一个元素或 tail_
  node_type tail_{&head_};  // 哑尾结点，next 指向最后一个元素或 head_
  size_t size_ = 0;
};
```

- 使用**两个哑结点**（head/tail）实现环形结构，简化边界判断。
- `tail_.next` **指向最后一个元素**（而非 tail 本身），便于 `push_back` O(1)。
- `pop_front` 返回 `unique_pointer`，所有权明确转移。
- `splice` 通过指针重接实现 O(1) 转移。

### 2.5 侵入式容器的内存布局

```mermaid
flowchart LR
    subgraph "linked_list<T>"
        Head["head_ (dummy)"]
        Tail["tail_ (dummy)"]
        Head -->|"next"| Node1["T1<br/>singly_linked<br/>next"]
        Node1 -->|"next"| Node2["T2<br/>singly_linked<br/>next"]
        Node2 -->|"next"| Tail
        Tail -->|"next (back)"| Node2
        Head -.->|"tail_.next<br/>= &last"| Node2
    end

    subgraph "lifo_inbox<T>"
        Stack["std::atomic&lt;pointer&gt; stack_"]
        Stack -->|"CAS<br/>lock-free"| N1["T_A"]
        N1 --> N2["T_B"]
        N2 --> N3["T_C"]
        N3 --> NB["(null)"]
        Stack -.->|"special"| SE["empty = nullptr"]
        Stack -.->|"special"| RB["blocked = &stack_"]
        Stack -.->|"special"| SC["closed = &stack_ + 1"]
    end
```

---

## 3. Telemetry / Metrics — 指标收集

### 3.1 整体架构

CAF 的 telemetry 系统是一个**层次化的指标收集框架**，支持 Prometheus 风格的指标暴露：

```
metric_registry
  +-- metric_family (base: prefix + name + label_names + helptext + unit + is_sum)
       +-- metric_family_impl<counter<T>> / ...<gauge<T>> / ...<histogram<T>>
            +-- metric_impl<Type> : metric (holds labels vector)
                 +-- counter<T> / gauge<T> / histogram<T> (actual value)
```

### 3.2 指标类型

| 类型 | 定义位置 | 语义 | 值类型 |
|------|---------|------|--------|
| `counter<ValueType>` | `counter.hpp:20` | 单调递增计数器 | `int64_t` 或 `double` |
| `gauge<ValueType>` | `gauge.hpp:20` | 可升可降的瞬时值 | `int64_t`(atomic) 或 `double`(CAS) |
| `histogram<ValueType>` | `histogram.hpp:23` | 分布观测直方图 | `int64_t` 或 `double` |
| `timer` | `timer.hpp:16` | 便捷耗时测量 RAII wrapper | uses `dbl_histogram` |

**counter 的实现**实际委托给 `gauge`：

```cpp
// libcaf_core/caf/telemetry/counter.hpp:20-85
template <class ValueType>
class counter {
  void inc(value_type amount) noexcept {
    CAF_ASSERT(amount >= 0);  // enforce monotonicity
    gauge_.inc(amount);
  }
private:
  gauge<value_type> gauge_;  // counter 内部用 gauge 存储
};
```

**gauge 的原子操作**对 `int64_t` 使用 `fetch_add`/`fetch_sub`，对 `double` 使用 CAS 循环：

```cpp
// libcaf_core/caf/telemetry/gauge.hpp:52-71
void inc(value_type amount) noexcept {
  if constexpr (has_int_value) {
    value_.fetch_add(amount);       // int64_t: atomic add
  } else {
    auto val = value_.load();
    auto new_val = val + amount;
    while (!value_.compare_exchange_weak(val, new_val)) {
      new_val = val + amount;       // double: CAS retry
    }
  }
}
```

**histogram** 使用动态数组存储桶边界，最后一个桶的 `upper_bound` 为 `+inf` 或 `max()`：

```cpp
// libcaf_core/caf/telemetry/histogram.hpp:70-80
void observe(value_type value) {
  for (size_t index = 0;; ++index) {
    auto& bucket = buckets_[index];
    if (value <= bucket.upper_bound) {
      bucket.count.inc();           // 增加匹配桶的计数
      sum_.inc(value);              // 累加总和
      return;
    }
  }
}
```

### 3.3 注册与工厂模式

`metric_registry` 提供三层工厂方法：

- **`*_family`**: 返回 `metric_family_impl` 指针，标签参数是标签名（不含值）
- **`*_instance`**: 返回具体指标指针，标签参数包含值
- **`*_singleton`**: 返回无标签维度的单例指标

```cpp
// libcaf_core/caf/telemetry/metric_registry.hpp:69-86
template <class ValueType = int64_t>
metric_family_impl<gauge<ValueType>>*
gauge_family(std::string_view prefix, std::string_view name,
             span_t<std::string_view> labels, std::string_view helptext,
             std::string_view unit = "1", bool is_sum = false);
```

所有创建/查询操作通过 `std::mutex` 保护，`metric_family` 内部也通过 `std::mutex` 保护指标实例映射。

### 3.4 Prometheus 集成

`collector::prometheus` (`collector/prometheus.hpp:24`) 将指标导出为 Prometheus 文本格式：

```cpp
std::string_view collect_from(const metric_registry& registry,
                               timestamp now = make_timestamp());
```

```mermaid
flowchart LR
    subgraph "Metric Registration"
        MR["metric_registry"]
        MF1["gauge_family: http_requests"]
        MF2["counter_family: caf_messages"]
        MF3["histogram_family: latency"]
    end

    subgraph "Collect Pipeline"
        MR -->|"collect(collector)"| PR["prometheus collector"]
        PR -->|"begin_scrape()"| BUF["char_buffer"]
        PR -->|"append_counter/gauge/histogram"| BUF
        PR -->|"end_scrape()"| OUT["std::string_view str()"]
    end

    subgraph "Output Format"
        OUT -->|"Prometheus text"| HTTP["HTTP /metrics"]
        OUT -->|"HELP / TYPE"| META["# HELP http_requests ...\n# TYPE http_requests gauge"]
        OUT -->|"data line"| DATA["http_requests{method=\"GET\"} 42 1234567890"]
    end
```

**关键实现细节**：

1. **缓存**：`family_info_` 缓存 `# HELP`/`# TYPE` 行，`histogram_info_` 缓存桶变量名，避免每次 scrape 重新生成。
2. **最小 scrape 间隔**：通过 `min_scrape_interval_` 控制缓存刷新频率。
3. **标签分隔符转换**：`separator_to_underline` 将 `.` 和 `-` 转换为 `_` 以符合 Prometheus 命名规范。
4. **桶与累计值**：直方图的每个桶输出累计计数（`_bucket{le="..."}`），另有 `_sum` 和 `_count`。

```cpp
// libcaf_core/caf/telemetry/collector/prometheus.cpp:290-310
template <class BucketType, class ValueType>
void prometheus::append_histogram_impl(...) {
  auto acc = size_t{0};
  for (; index < buckets.size(); ++index) {
    acc += buckets[index].count.value();           // cumulative count
    append(buf_, vm[index], acc, ' ', ...);
  }
  append(buf_, vm[index++], sum, ' ', ...);         // _sum
  append(buf_, vm[index++], acc, ' ', ...);         // _count
}
```

### 3.5 Actor 级别指标

`actor_metrics` (`actor_metrics.hpp:12`) 定义每个 actor 可选的细粒度指标：

```cpp
struct actor_metrics {
  int_counter* processed_messages = nullptr;  // 处理消息总数
  dbl_histogram* processing_time = nullptr;    // 处理耗时分布
  dbl_histogram* mailbox_time = nullptr;       // 消息等待时间分布
  int_gauge* mailbox_size = nullptr;           // 当前队列大小
  int_gauge* running_count = nullptr;          // 当前同类 actor 数量
};
```

---

## 4. Logging — 日志基础设施

### 4.1 三层架构

CAF 的日志系统采用三层设计：

```
logger (abstract base)
  +-- provides log() / trace() / entrypoint static API
  +-- manages thread_local current logger instance
  +-- concrete: asynchronous_logger (production)
       +-- start() starts background threads
       +-- stop() stops background threads
       +-- make(sys) factory method
```

```cpp
// libcaf_core/caf/logger.hpp:28-248
class logger : public abstract_ref_counted {
  static void log(unsigned level, std::string_view component,
                  format_string_with_location fmt_str, Ts&&... args);
  static entrypoint log(unsigned level, std::string_view component,
                         std::source_location loc);
  static trace_exit_guard trace(std::string_view component, ...);
  virtual bool accepts(unsigned level, std::string_view component_name) = 0;
  static logger* current_logger();
  static void current_logger(logger* ptr);
};
```

```cpp
// libcaf_core/caf/detail/asynchronous_logger.hpp:16-28
class asynchronous_logger : public logger {
public:
  virtual void start() = 0;
  virtual void stop() = 0;
  static intrusive_ptr<asynchronous_logger> make(actor_system& sys);
};
```

### 4.2 日志级别

```cpp
// libcaf_core/caf/detail/log_level.hpp
#define CAF_LOG_LEVEL_QUIET   0
#define CAF_LOG_LEVEL_ERROR   200
#define CAF_LOG_LEVEL_WARNING 300
#define CAF_LOG_LEVEL_INFO    400
#define CAF_LOG_LEVEL_DEBUG   500
#define CAF_LOG_LEVEL_TRACE   600
```

### 4.3 log::event — 日志事件的统一表示

`log::event` 是日志的核心数据载体（`log/event.hpp:34`）：

```cpp
class event : public ref_counted {
  unsigned level_;
  std::string_view component_;
  uint_least32_t line_number_;
  const char* file_name_;
  const char* function_name_;
  caf::actor_id aid_;
  caf::timestamp timestamp_;
  std::thread::id tid_;
  chunked_string message_;              // 分块字符串（避免堆分配）
  const field_node* first_field_;       // 结构化字段链表
  std::pmr::monotonic_buffer_resource resource_;  // 连续内存分配器
};
```

**结构化日志设计**:

event 支持**用户定义的结构化字段**，通过 `event_fields_builder` 构建：

```cpp
// libcaf_core/caf/log/event.hpp:210-291
class event_fields_builder {
  // 支持添加的字段类型：
  // - 整数/布尔: field("key", value)
  // - 浮点数:    field("key", 3.14)
  // - 字符串:    field("key", "value")
  // - 格式化:    field("key", "format {}", arg)
  // - 嵌套:      field("key", [](auto& nested) { nested.field(...); })
};
```

最终的构造和发送通过 `event_sender` 完成：

```cpp
// libcaf_core/caf/log/event.cpp:130-135
void event_sender::send() && {
  if (logger_) {
    event_->first_field_ = fields_.build().head;
    logger_->do_log(std::move(event_));
  }
}
```

### 4.4 日志与 Actor System 的集成

1. **线程局部存储**: `logger::current_logger()` 通过 `thread_local` 指针维护当前线程的 logger 实例。`actor_system` 启动时设置 `current_logger(sys)`。
2. **Component 过滤**: `logger::accepts(level, component)` 允许每个 logger 按组件过滤。
3. **Actor ID 追踪**: 每个日志事件记录 `thread_local_aid()`，可在日志输出中关联到具体 actor。
4. **宏封装**: `CAF_LOG_DEBUG`, `CAF_LOG_INFO` 等宏通过 `CAF_LOG_IMPL` 封装了 `current_logger` 获取和 `accepts` 检查。

### 4.5 日志事件的数据流

```mermaid
flowchart LR
    subgraph "Producers"
        ACTOR["actor"]
        MACRO["CAF_LOG_DEBUG(msg)"]
        API["logger::log(level, component, fmt, args...)"]
    end

    subgraph "Event Construction"
        ACTOR --> API
        MACRO --> API
        API -->|"entrypoint.message()"| ES["event_sender"]
        ES -->|"field()..."| FB["event_fields_builder\nmonotonic_buffer_resource"]
        ES -->|"send()"| EVT["log::event_ptr\n(ref_counted)"]
    end

    subgraph "Consumption"
        EVT -->|"logger_->do_log()"| AL["asynchronous_logger"]
        AL -->|"accepts() check"| FILTER{level + component\nfilter?}
        FILTER -->|"yes"| BG["background thread queue"]
        BG -->|"async write"| OUTPUT["file / stdout"]
        FILTER -->|"no"| DROP["dropped"]
    end
```

---

## 5. Policy 与 Mixin — 可定制化设计

### 5.1 Policy-based 设计

CAF 使用 **policy-based design** 来参数化 actor 的行为。每个 policy 是一个结构体，通过类型别名和静态常量/方法定义行为契约。

#### 5.1.1 Requester Policy 层次

Request 消息的发送策略决定了 actor 如何发送请求并等待响应：

| Policy | File | Use | `self_pointer` | enable_request | enable_fan_out |
|--------|------|-----|----------------|----------------|----------------|
| `sender` | `sender.hpp:15` | 纯发送（无 request） | `abstract_actor*` | false | false |
| `blocking_requester` | `blocking_requester.hpp:64` | 阻塞式 actor | `abstract_blocking_actor*` | true | false |
| `event_based_requester` | `event_based_requester.hpp:113` | 事件驱动 actor | `abstract_scheduled_actor*` | true | true |
| `typed_event_based_requester<Interface>` | `typed_event_based_requester.hpp:13` | 类型化 actor | 同 event_based | true | true |

**核心接口** (以 `event_based_requester` 为例)：

```cpp
// libcaf_core/caf/policy/event_based_requester.hpp:113-188
struct event_based_requester {
  using self_pointer = abstract_scheduled_actor*;
  using signatures = none_t;
  using context_guard = unit_t;  // 无需守卫（事件驱动）

  static constexpr bool enable_delegate = true;
  static constexpr bool enable_request = true;
  static constexpr bool enable_fan_out_request = true;

  // 响应句柄类型映射
  template <class T> using response_handle = event_based_response_handle_t<T>;
  template <class T> using delayed_response_handle = event_based_delayed_response_handle_t<T>;
  template <class Policy, class T> using fan_out_response_handle = ...;

  // 静态方法定义行为
  static scheduler* context(self_pointer self) noexcept;
  static void send(self_pointer self, mailbox_element_ptr&& what, scheduler* sched);
  static actor_clock& clock(self_pointer self);
  static disposable request_response_timeout(self_pointer self, timespan d, message_id mid);
};
```

**`typed_event_based_requester` 委托给 `event_based_requester`**，附加 `signatures` 类型信息：

```cpp
// libcaf_core/caf/policy/typed_event_based_requester.hpp:13-91
template <class MessagingInterface>
struct typed_event_based_requester {
  using untyped = event_based_requester;
  using signatures = typename MessagingInterface::signatures;
  // 其余全部委托给 untyped
};
```

#### 5.1.2 传递语义 Policy

```cpp
// libcaf_core/caf/policy/by_value.hpp
struct by_value_t {};
inline constexpr by_value_t by_value = by_value_t{};

// libcaf_core/caf/policy/by_reference.hpp
struct by_reference_t {};
inline constexpr by_reference_t by_reference = by_reference_t{};
```

这些空标记类型用于传递语义重载，例如在序列化/反序列化时指示 `by_value` 或 `by_reference`。

#### 5.1.3 合并策略 Policy

```cpp
// libcaf_core/caf/policy/select_any.hpp:52
template <class ResponseType>
class select_any {  // 取第一个到达的响应
  using tag_type = select_any_tag_t;
};

// libcaf_core/caf/policy/select_all.hpp:170
class select_all {  // 收集所有响应
  using tag_type = select_all_tag_t;
};
```

用于 `fan_out_request` 的响应合并策略。

#### 5.1.4 `policy::arg` — 编译期分发

```cpp
// libcaf_core/caf/policy/arg.hpp:9-18
template <class... Ts>
struct arg {
  static const arg value;  // 作为函数参数，触发重载决议
};
```

用于在函数调用中传递策略标记，编译期选择正确重载。

### 5.2 Mixin 模式

Mixin 模式通过 C++ 模板继承在 actor 类型上叠加功能。

#### 5.2.1 `mixin::requester`

```cpp
// libcaf_core/caf/mixin/requester.hpp
// 通过 CAF_ADD_DEPRECATED_REQUEST_API 宏添加旧的 request API
// 所有 request/fan_out_request 方法委托给新的 mail API

#define CAF_ADD_DEPRECATED_REQUEST_API                                         \
  template <message_priority P = message_priority::normal, ...>                \
  auto request(const Handle& dest, std::chrono::duration<Rep, Period> timeout, \
               Args&&... args) {                                               \
    return this->mail(std::forward<Args>(args)...).request(dest, timeout);     \
  }
```

#### 5.2.2 `mixin::actor_widget` — Qt 集成

```cpp
// libcaf_core/caf/mixin/actor_widget.hpp:22-99
template <typename Base, int EventId = static_cast<int>(QEvent::User + 31337)>
class actor_widget : public Base {
  void init(actor_system& system) {
    companion_ = system.make_companion();
    self()->on_enqueue([=](mailbox_element_ptr ptr) {
      qApp->postEvent(this, new event_type(std::move(ptr)));
    });
  }

  bool event(QEvent* event) override {
    if (event->type() == static_cast<QEvent::Type>(EventId)) {
      auto* ptr = static_cast<event_type*>(event);
      if (ptr && alive_) {
        self_ptr->context(&sys_->scheduler());
        std::ignore = self_ptr->consume(ptr->mptr);
        return true;
      }
    }
    return Base::event(event);
  }
};
```

这是 actor 模型与 Qt GUI 框架之间的集成层：通过 `QEvent::postEvent` 将 actor 消息桥接到 Qt 事件队列，在 Qt 主循环中消费消息。

### 5.3 Policy 选择影响 Actor 行为

```mermaid
flowchart TD
    subgraph "Compile-time"
        ACTOR["actor class\ntemplate<typename Policy>"]
        POL["Policy parameter\nevent_based_requester"]
        POL -->|"determines"| SELF["self_pointer type"]
        POL -->|"determines"| SIG["signatures type info"]
        POL -->|"determines"| ENABLE["enable_request = true/false"]
        POL -->|"determines"| HANDLE["response_handle type"]
    end

    subgraph "Runtime Behavior"
        ACTOR -->|"uses"| SEND["mail(...).send(dst)"]
        ACTOR -->|"conditional"| REQ["mail(...).request(dst, timeout)"]
        ACTOR -->|"conditional"| FAN["mail(...).fan_out_request(...)"]

        SEND -->|"self->enqueue()"| MAILBOX["target mailbox"]
        REQ -->|"new_request_id() + response_timeout()"| MAILBOX
        FAN -->|"multiple targets + merge policy"| MAILBOX
    end

    subgraph "Response Handling"
        MAILBOX -->|"message match"| HTYPE["response_handle<T>\nevent_based / blocking"]
        HTYPE -->|"async"| CB["callback\n(event_based)"]
        HTYPE -->|"sync"| RESULT["await()\n(blocking)"]
    end
```

---

## 6. Meta — 编译期类型注解系统

### 6.1 核心结构

`meta::handler` 和 `meta::handler_list` 提供**编译期的接口类型描述**，用于**静态类型化 actor 的接口兼容性检查**。

```cpp
// libcaf_core/caf/meta/handler.hpp:17-113
struct handler {
  type_id_list inputs;   // 输入参数类型列表
  type_id_list outputs;  // 输出参数类型列表
};

struct handler_list {
  size_t size;          // handler 数量
  const handler* data;  // handler 数组指针
  bool contains(const handler& what) const noexcept;
};
```

### 6.2 类型到 handler 的编译期转换

```cpp
// libcaf_core/caf/meta/handler.hpp:89-113
template <class... Out, class... In>
struct handler_from_signature<result<Out...>(In...)> {
  static constexpr handler value = {make_type_id_list<In...>(),
                                    result_to_type_id_list<Out...>::value};
};

template <class... Signature>
struct handlers_from_signature_list<type_list<Signature...>> {
  static constexpr meta::handler handlers_data[]
    = {handler_from_signature<Signature>::value...};
  static constexpr meta::handler_list handlers{sizeof...(Signature), handlers_data};
};
```

**工作原理**: 给定 `result<Out>(In)` 签名，提取输入和输出类型为 `type_id_list`，构成 `handler`。多个签名构成 `handler_list`。

### 6.3 assignable 检查

```cpp
// libcaf_core/caf/meta/handler.cpp:60-76
bool assignable(const handler_list& lhs, const handler_list& rhs) noexcept {
  if (lhs.size > rhs.size) return false;
  if (lhs.data == rhs.data) return true;
  for (size_t index = 0; index < lhs.size; ++index) {
    if (!rhs.contains(lhs.data[index])) return false;
  }
  return true;
}
```

用于**子类型化**（interface subtyping）：检查 `lhs`（子类型）的每个 handler 是否都存在于 `rhs`（父类型）中，如果成立，则 `lhs` 是 `rhs` 的子类型。

### 6.4 在序列化中的应用

`handler_list` 和 `assignable` 主要用于：
- **类型化 actor 的接口兼容性检查**：确保两个 actor 可以安全地建立消息通道
- **序列化注册**：`type_id_list` 用于在序列化时确定字段编号和类型
- **动态消息匹配**：通过 `type_id_list` 在运行时匹配消息类型

---

## 7. Hash — 哈希工具

### 7.1 FNV-1a 哈希

```cpp
// libcaf_core/caf/hash/fnv.hpp:30-183
template <class T>
class fnv : public save_inspector_base<fnv<T>> {
  static constexpr T init() noexcept {
    if constexpr (sizeof(T) == 4) return 0x811C9DC5u;
    else return 0xCBF29CE484222325ull;
  }

  void append(const uint8_t* begin, const uint8_t* end) noexcept {
    if constexpr (sizeof(T) == 4)
      while (begin != end)
        result = (*begin++ ^ result) * 0x01000193u;
    else
      while (begin != end)
        result = (*begin++ ^ result) * 1099511628211ull;
  }
};
```

`fnv` 继承自 `save_inspector_base`，使其可作为 CAF 序列化框架的 **inspector** 使用，能直接对任意可序列化类型计算哈希值：

```cpp
auto hash = hash::fnv<uint64_t>::compute(my_object, another_value);
```

### 7.2 SHA-1

```cpp
// libcaf_core/caf/hash/sha1.hpp:22-183
class sha1 : public save_inspector_base<sha1> {
  static constexpr size_t hash_size = 20;  // 160-bit
  using result_type = std::array<std::byte, hash_size>;
  static result_type compute(Ts&&... xs) noexcept;
};
```

两种哈希都采用了相同的设计模式：**继承 `save_inspector_base`**，使其能够"无感"遍历任意数据结构。这是 CAF 序列化框架的独特用法——inspector 接口不仅用于序列化/反序列化，还用于计算哈希值和校验和。

---

## 8. 总结

| 模块 | 核心设计模式 | 关键文件 |
|------|------------|---------|
| **libcaf_test** | BDD DSL + 确定性调度 + RAII scope | `test.hpp`, `scenario.hpp`, `fixture/deterministic.hpp` |
| **Intrusive** | 侵入式链表 + 无锁 CAS + 三状态标记 | `lifo_inbox.hpp`, `linked_list.hpp`, `singly_linked.hpp` |
| **Telemetry** | 层次化 registry + family + instance + Prometheus 导出 | `metric_registry.hpp`, `counter.hpp`, `gauge.hpp`, `histogram.hpp`, `collector/prometheus.hpp` |
| **Logging** | 结构化事件 + 分块字符串 + 异步输出 + 组件过滤 | `logger.hpp`, `log/event.hpp`, `detail/asynchronous_logger.hpp` |
| **Policy** | 基于策略的设计 + 编译期分发 + 传递语义标记 | `policy/event_based_requester.hpp`, `policy/blocking_requester.hpp` |
| **Mixin** | CRTP + Qt 事件桥接 | `mixin/actor_widget.hpp`, `mixin/requester.hpp` |
| **Meta** | 编译期类型描述 + 接口子类型检查 | `meta/handler.hpp`, `meta/handler.cpp` |
| **Hash** | Inspector-as-hasher + FNV-1a / SHA-1 | `hash/fnv.hpp`, `hash/sha1.hpp` |

### 关键架构洞见

1. **无锁乃核心性能基石**：`lifo_inbox` 的 CAS-based push 是 actor 邮箱的并发基石，其三状态特殊指针设计（empty/blocked/closed + 数据指针复用一个 `std::atomic`）是极致的空间优化。一个 `std::atomic<pointer>` 编码了队列的全部状态。

2. **测试框架重塑调度语义**：`deterministic` fixture 通过替换整个 `actor_system_impl`——从 `scheduler`、`mailbox_factory`、`clock` 到 `actor_registry`——将并行调度变为串行可控。这是 CAF 可测试性的核心突破：非侵入式测试（不需修改 actor 代码）通过依赖注入实现。

3. **Telemetry 是 actor 系统的一等公民**：`metric_registry` 通过 `actor_system_impl::metrics()` 对 system 组件暴露，`actor_metrics` 为每个 actor 提供可选的细粒度指标。Prometheus collector 通过 `metric_registry::collect()` 访问者模式遍历所有 family的 所有 instance，无锁读取指标值。

4. **Policy-based design 的可组合性**：通过静态多态（模板参数），CAF 在编译期选择完整的 actor 行为——`sender` 仅支持纯发消息，`blocking_requester` 增加了同步 request，`event_based_requester` 增加了异步 request 和 fan-out，`typed_event_based_requester` 在其上附加类型安全。编译期零开销抽象。

5. **Inspector 模式统一序列化与哈希**：`fnv` 和 `sha1` 继承 `save_inspector_base`，使任何可序列化类型自动获得哈希能力——这是对 CAF 序列化框架的创造性复用。`begin_field`/`end_field`/`value` 调用链即构成哈希输入流。
