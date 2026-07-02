// =============================================================================
// CAF Telemetry / Metrics Demo
// =============================================================================
//
// 概念演示：
//   1. metric_registry 层次化指标注册
//   2. counter（单调递增计数器）
//   3. gauge（可升可降的瞬时值）
//   4. histogram（分布观测直方图）
//   5. timer（便捷耗时测量 RAII wrapper）
//   6. Prometheus collector 导出
//   7. label 维度聚合
// =============================================================================

#include <chrono>
#include <cstdint>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "caf/actor_system.hpp"
#include "caf/caf_main.hpp"
#include "caf/event_based_actor.hpp"
#include "caf/scoped_actor.hpp"
#include "caf/telemetry/collector/prometheus.hpp"
#include "caf/telemetry/counter.hpp"
#include "caf/telemetry/gauge.hpp"
#include "caf/telemetry/histogram.hpp"
#include "caf/telemetry/label_view.hpp"
#include "caf/telemetry/metric_registry.hpp"
#include "caf/telemetry/timer.hpp"

using namespace caf;
using namespace std::chrono_literals;

// =============================================================================
// 1. Counter 演示：网站访问量统计
// =============================================================================

void demo_counter(actor_system& sys, telemetry::metric_registry& reg) {
  sys.println("\n--- [1] Counter 演示：网站访问量统计 ---");

  // 创建 counter family（带 method 和 endpoint 标签维度）
  auto* family = reg.counter_family(
    "http",                   // prefix
    "requests_total",         // name
    {"method", "endpoint"},   // 标签名字
    "Total number of HTTP requests",
    "1",                      // unit
    true                      // is_sum = true（累加总量）
  );

  // 获取带具体标签值的实例
  auto* get_reqs  = family->get_or_add({{"method", "GET"}, {"endpoint", "/api/users"}});
  auto* post_reqs = family->get_or_add({{"method", "POST"}, {"endpoint", "/api/users"}});
  auto* get_home  = family->get_or_add({{"method", "GET"}, {"endpoint", "/"}});

  // 模拟访问
  for (int i = 0; i < 10; ++i) {
    get_reqs->inc();   // GET /api/users
    if (i % 3 == 0) {
      post_reqs->inc(); // POST /api/users（每 3 次中有 1 次）
    }
    get_home->inc();   // GET /
  }

  // 对特定 endpoint 批量递增
  get_reqs->inc(5);    // 再增加 5 次 GET /api/users

  // 读取并打印值
  sys.println("  GET  /api/users  = {} 次", get_reqs->value());
  sys.println("  POST /api/users  = {} 次", post_reqs->value());
  sys.println("  GET  /           = {} 次", get_home->value());
}

// =============================================================================
// 2. Gauge 演示：在线用户数
// =============================================================================

void demo_gauge(actor_system& sys, telemetry::metric_registry& reg) {
  sys.println("\n--- [2] Gauge 演示：在线用户数 ---");

  // 创建 gauge singleton（无标签）
  auto* online_users = reg.gauge_singleton<int64_t>(
    "app",
    "online_users",
    "Current number of online users",
    "1"
  );

  // 模拟用户上下线
  online_users->inc(100);   // 100 人上线
  sys.println("  online_users = {}（100 人上线）", online_users->value());

  online_users->inc(50);    // 又 50 人上线
  sys.println("  online_users = {}（又 50 人上线）", online_users->value());

  online_users->dec(30);    // 30 人下线
  sys.println("  online_users = {}（30 人下线）", online_users->value());

  // 设置绝对值
  online_users->value(200); // 直接设为 200
  sys.println("  online_users = {}（设为 200）", online_users->value());

  // 带标签的 gauge：按区域统计
  auto* family = reg.gauge_family(
    "app",
    "online_users_by_region",
    {"region"},
    "Online users by geographic region",
    "1"
  );

  auto* asia   = family->get_or_add({{"region", "asia"}});
  auto* europe = family->get_or_add({{"region", "europe"}});

  asia->inc(500);
  europe->inc(300);
  sys.println("  online_users(asia)   = {}", asia->value());
  sys.println("  online_users(europe) = {}", europe->value());
}

// =============================================================================
// 3. Histogram 演示：请求延迟分布
// =============================================================================

void demo_histogram(actor_system& sys, telemetry::metric_registry& reg) {
  sys.println("\n--- [3] Histogram 演示：请求延迟分布 ---");

  // 定义桶边界（最后一个桶自动为 +inf）
  std::vector<int64_t> bounds = {5, 10, 25, 50, 100, 250, 500, 1000};

  // 创建 histogram family（带 endpoint 标签）
  auto* family = reg.histogram_family<int64_t>(
    "http",
    "request_duration_ms",
    {"endpoint"},
    bounds,
    "HTTP request duration in milliseconds",
    "ms"
  );

  auto* users_api = family->get_or_add({{"endpoint", "/api/users"}});
  auto* home_page = family->get_or_add({{"endpoint", "/"}});

  // 模拟请求耗时
  auto rng = std::mt19937{42};
  auto dist = std::lognormal_distribution<double>{3.0, 0.5};

  for (int i = 0; i < 100; ++i) {
    auto val = static_cast<int64_t>(dist(rng));
    users_api->observe(val);
  }

  for (int i = 0; i < 50; ++i) {
    home_page->observe(static_cast<int64_t>(dist(rng) * 0.5));
  }

  // 统计总观测次数（遍历所有桶的计数之和）
  auto count_observations = [](auto* h) -> int64_t {
    int64_t total = 0;
    for (auto& b : h->buckets())
      total += b.count.value();
    return total;
  };

  sys.println("  /api/users: {} observations", count_observations(users_api));
  sys.println("  /:          {} observations", count_observations(home_page));
  sys.println("  /api_users total sum: {} ms", users_api->sum());
}

// =============================================================================
// 4. Timer 演示：RAII 耗时测量
// =============================================================================

void demo_timer(actor_system& sys, telemetry::metric_registry& reg) {
  sys.println("\n--- [4] Timer 演示：RAII 耗时测量 ---");

  // 注册 timer（本质上是 double 类型的 histogram）
  std::vector<double> bounds = {0.01, 0.05, 0.1, 0.5, 1.0};
  auto* hist = reg.histogram_singleton<double>(
    "app",
    "operation_duration_seconds",
    bounds,
    "Duration of operations in seconds",
    "seconds"
  );

  {
    // timer 是 RAII wrapper，析构时自动记录耗时
    telemetry::timer t{*hist};

    // 模拟一些工作
    std::this_thread::sleep_for(10ms);

    sys.println("  timer scope completed (slept ~10ms)");
  } // 此处 timer 析构，自动记录耗时

  auto total_count = [](auto* h) -> int64_t {
    int64_t n = 0;
    for (auto& b : h->buckets())
      n += b.count.value();
    return n;
  };

  sys.println("  operation_duration count = {}", total_count(hist));
  sys.println("  operation_duration sum   = {} s", hist->sum());
}

// =============================================================================
// 5. Prometheus 导出演示
// =============================================================================

void demo_prometheus(actor_system& sys, telemetry::metric_registry& reg) {
  sys.println("\n--- [5] Prometheus 文本格式导出 ---");

  // 创建 Prometheus collector 实例（collect_from 是成员方法，非静态）
  telemetry::collector::prometheus prom;
  auto output = prom.collect_from(reg);

  sys.println("--- Prometheus Output Begin ---");
  // 打印前 30 行
  auto lines = std::string_view{output};
  size_t pos = 0;
  int line_count = 0;
  while (pos < lines.size() && line_count < 30) {
    auto next = lines.find('\n', pos);
    if (next == std::string_view::npos)
      next = lines.size();
    auto line = lines.substr(pos, next - pos);
    if (!line.empty()) {
      sys.println("  {}", line);
    }
    pos = next + 1;
    ++line_count;
  }
  if (pos < lines.size())
    sys.println("  ... ({} more lines)", lines.size() - pos);
  sys.println("--- Prometheus Output End ---");
}

// =============================================================================
// 6. Main
// =============================================================================

void caf_main(actor_system& sys) {
  sys.println("============================================================");
  sys.println("  CAF Telemetry / Metrics Demo");
  sys.println("============================================================");

  // 获取 metric_registry
  auto& reg = sys.metrics();

  // 逐个演示（传递 sys 用于 println 输出）
  demo_counter(sys, reg);
  demo_gauge(sys, reg);
  demo_histogram(sys, reg);
  demo_timer(sys, reg);

  // Prometheus 导出
  demo_prometheus(sys, reg);

  sys.println("\n============================================================");
  sys.println("  Telemetry Demo Complete");
  sys.println("============================================================");
}

CAF_MAIN()
