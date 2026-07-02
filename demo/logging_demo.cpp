// =============================================================================
// CAF Logging Demo — 结构化日志
// =============================================================================
//
// 概念演示：
//   1. 旧式宏 CAF_LOG_INFO / CAF_LOG_DEBUG / CAF_LOG_ERROR 的使用
//   2. 新版结构化日志 API（entrypoint + fields）
//   3. 日志级别过滤
//   4. 组件名过滤
//   5. Actor 内记录日志（自动关联 actor_id）
//   6. log::event 结构化字段
// =============================================================================

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

#include "caf/actor_system.hpp"
#include "caf/caf_main.hpp"
#include "caf/event_based_actor.hpp"
#include "caf/log/event.hpp"
#include "caf/log/level.hpp"
#include "caf/logger.hpp"
#include "caf/scoped_actor.hpp"
#include "caf/type_id.hpp"

using namespace caf;
using namespace std::literals;

// 定义日志组件名
#define LOG_COMPONENT "demo"

// =============================================================================
// 1. 使用新版 entrypoint API 记录结构化日志
// =============================================================================

void log_structured(const std::string& message, int32_t code, double value) {
  // entrypoint: 只需传入日志级别和组件名
  // .message(): 设置日志消息体（支持格式化）
  // .field():   添加结构化键值对字段
  // .send():    发送事件到 logger
  logger::log(log::level::info, LOG_COMPONENT)
    .message("structured event: {}", message)
    .field("code", code)
    .field("value", value)
    .field("category", "demo")
    .send();
}

void log_warning(const std::string& warning_msg) {
  logger::log(log::level::warning, LOG_COMPONENT)
    .message("warning occurred: {}", warning_msg)
    .field("severity", "moderate")
    .field("source", __func__)
    .send();
}

void log_error_with_fields(const std::string& error_msg, int32_t error_code) {
  logger::log(log::level::error, LOG_COMPONENT)
    .message("error: {}", error_msg)
    .field("error_code", error_code)
    .field("component", LOG_COMPONENT)
    .send();
}

// =============================================================================
// 2. 使用旧式宏记录日志
// =============================================================================
//
// 注意：旧式宏需要先定义 CAF_LOG_COMPONENT，然后在 actor_system 初始化
// logger 后才能使用。这些宏在 logger 未初始化时会被静默丢弃。
// =============================================================================

// =============================================================================
// 3. Actor 内部日志 —— 自动关联 actor_id
// =============================================================================

behavior logging_actor(event_based_actor* self) {
  self->println("[logging_actor] started");

  // 在 actor 内部记录日志，event 会自动带上当前 actor 的 ID
  logger::log(log::level::info, LOG_COMPONENT)
    .message("actor started, id = {}", self->id())
    .field("actor_id", static_cast<int64_t>(self->id()))
    .field("type", "logging_actor")
    .send();

  return {
    [self](const std::string& msg) {
      // 处理消息时记录结构化日志
      logger::log(log::level::debug, LOG_COMPONENT)
        .message("processing message")
        .field("actor_id", static_cast<int64_t>(self->id()))
        .field("message_length", static_cast<int64_t>(msg.size()))
        .field("content_preview", msg.substr(0, 50))
        .send();

      self->println("[logging_actor] received: {}", msg);
      return std::string{"processed: "} + msg;
    },
    [self](ping_atom) -> std::string {
      logger::log(log::level::trace, LOG_COMPONENT)
        .message("ping received")
        .field("actor_id", static_cast<int64_t>(self->id()))
        .send();
      return "pong";
    },
    after(5s) >> [self] {
      logger::log(log::level::info, LOG_COMPONENT)
        .message("logging_actor shutting down after timeout")
        .field("actor_id", static_cast<int64_t>(self->id()))
        .send();
      self->println("[logging_actor] timeout, shutting down");
      self->quit();
    },
  };
}

// =============================================================================
// 4. 嵌套结构化字段演示
// =============================================================================

void log_nested_fields() {
  // 演示嵌套字段：使用 lambda 初始化器创建子字段
  logger::log(log::level::info, LOG_COMPONENT)
    .message("request completed with nested metadata")
    .field("request_id", 1001)
    .field("timing", [](log::event_fields_builder& nested) {
      nested.field("start_ms", 0.0);
      nested.field("duration_ms", 42.5);
      nested.field("end_ms", 42.5);
    })
    .field("tags", [](log::event_fields_builder& nested) {
      nested.field("env", "staging");
      nested.field("version", "2.1.0");
    })
    .send();
}

// =============================================================================
// 5. Main
// =============================================================================

void caf_main(actor_system& sys) {
  sys.println("============================================================");
  sys.println("  CAF Logging Demo");
  sys.println("============================================================");
  sys.println("");
  sys.println("  NOTE: To see log output, enable console logging in");
  sys.println("  caf-application.conf:");
  sys.println("    caf.logger.console.verbosity = \"debug\"");
  sys.println("");

  // --------------------------------------------------------------------------
  // 5.1 直接使用 logger 记录不同级别的日志
  // --------------------------------------------------------------------------
  sys.println("--- [1] Basic Log Entries (Info / Warning / Error) ---");

  log_structured("system initialized", 0, 1.0);
  log_warning("disk usage above 80%");
  log_error_with_fields("connection timeout", 503);

  // --------------------------------------------------------------------------
  // 5.2 Debug 级别日志（需要日志配置允许 debug 级别）
  // --------------------------------------------------------------------------
  sys.println("\n--- [2] Debug & Trace Logging ---");

  logger::log(log::level::debug, LOG_COMPONENT)
    .message("debug: cache miss for key={}", "user:12345")
    .field("cache_key", "user:12345")
    .field("cache_size", 1024)
    .send();

  logger::log(log::level::trace, LOG_COMPONENT)
    .message("trace: entering function process_request")
    .field("function", "process_request")
    .field("args_count", 3)
    .send();

  // --------------------------------------------------------------------------
  // 5.3 嵌套结构化字段
  // --------------------------------------------------------------------------
  sys.println("\n--- [3] Nested Structured Fields ---");

  log_nested_fields();

  // --------------------------------------------------------------------------
  // 5.4 Actor 内部日志
  // --------------------------------------------------------------------------
  sys.println("\n--- [4] Actor-level Logging ---");

  auto act = sys.spawn(logging_actor);
  std::this_thread::sleep_for(100ms);

  scoped_actor self{sys};
  self->mail(std::string{"hello from main"}).send(act);
  self->mail(std::string{"second message with longer content for demo"}).send(act);
  self->mail(ping_atom_v).send(act);

  std::this_thread::sleep_for(200ms);

  // --------------------------------------------------------------------------
  // 5.5 演示格式化消息
  // --------------------------------------------------------------------------
  sys.println("\n--- [5] Formatted Log Messages ---");

  int32_t user_count = 42;
  std::string service_name = "auth-service";

  logger::log(log::level::info, LOG_COMPONENT)
    .message("service {} processed {} users", service_name, user_count)
    .field("service", service_name)
    .field("user_count", user_count)
    .field("status", "ok")
    .send();

  // --------------------------------------------------------------------------
  // 清理
  // --------------------------------------------------------------------------
  self->send_exit(act, exit_reason::user_shutdown);

  sys.println("\n============================================================");
  sys.println("  Logging Demo Complete");
  sys.println("============================================================");
}

// 需要 atom 定义才能使用 ping_atom
CAF_BEGIN_TYPE_ID_BLOCK(logging_demo, first_custom_type_id)
  CAF_ADD_ATOM(logging_demo, ping_atom)
CAF_END_TYPE_ID_BLOCK(logging_demo)

CAF_MAIN(id_block::logging_demo)
