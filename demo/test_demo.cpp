// =============================================================================
// CAF libcaf_test Demo — BDD 风格单元测试
// =============================================================================
//
// 概念演示：
//   1. SUITE / TEST 宏定义测试用例
//   2. SCENARIO / GIVEN / WHEN / THEN BDD 风格
//   3. deterministic fixture（确定性调度）
//   4. check_eq / check 等断言宏
//   5. expect / allow / disallow 消息匹配 DSL
//   6. inject / dispatch_messages / advance_time
// =============================================================================

#include "caf/test/caf_test_main.hpp"
#include "caf/test/fixture/deterministic.hpp"
#include "caf/test/test.hpp"

#include "caf/actor_from_state.hpp"
#include "caf/actor_system.hpp"
#include "caf/event_based_actor.hpp"

using namespace caf;
using namespace std::literals;

// =============================================================================
// 1. 定义测试中用到的消息类型
// =============================================================================

CAF_BEGIN_TYPE_ID_BLOCK(test_demo, first_custom_type_id)

  CAF_ADD_ATOM(test_demo, ping_atom)
  CAF_ADD_ATOM(test_demo, pong_atom)
  CAF_ADD_ATOM(test_demo, work_atom)
  CAF_ADD_ATOM(test_demo, result_atom)
  CAF_ADD_ATOM(test_demo, reset_atom)

CAF_END_TYPE_ID_BLOCK(test_demo)

// =============================================================================
// 2. 定义测试中使用的 Actor
// =============================================================================

/// 简单的 echo actor：返回收到的字符串反转
behavior echo_actor(event_based_actor* self) {
  return {
    [self](const std::string& msg) -> std::string {
      self->println("[echo] received: {}", msg);
      return std::string{msg.rbegin(), msg.rend()};
    },
    [](ping_atom) -> std::string {
      return "pong";
    },
  };
}

/// 有状态的 worker actor：可以通过 work_atom 提交任务，完成后返回结果
struct worker_state {
  event_based_actor* self;
  int32_t task_count = 0;

  worker_state(event_based_actor* selfptr) : self(selfptr) {
  }

  behavior make_behavior() {
    return {
      [this](work_atom, const std::string& task) -> std::string {
        ++task_count;
        auto result = "done: " + task;
        self->println("[worker] completed task #{}: {}", task_count, task);
        return result;
      },
      [this](reset_atom) {
        task_count = 0;
      },
      [this](ping_atom) -> int32_t {
        return task_count;
      },
    };
  }
};

// =============================================================================
// 3. 测试用例：使用 TEST 宏
// =============================================================================

// 定义一个 fixture，继承 deterministic 以获得确定性调度
struct my_fixture : caf::test::fixture::deterministic {
  // fixture 自动提供 sys (actor_system) 和 cfg (actor_system_config)
};

// 使用 WITH_FIXTURE 注入 fixture
WITH_FIXTURE(my_fixture)

TEST("echo actor reverses strings") {
  // 创建一个 echo actor
  auto act = sys.spawn(echo_actor);

  // 注入消息到 actor
  inject(ping_atom_v).to(act);

  // 验证下一条消息
  expect<std::string>().from(act).to(act);

  // 发送字符串并验证
  inject(std::string{"hello"}).to(act);
  expect<std::string>().with(std::string{"olleh"}).from(act).to(act);

  // 检查没有多余消息
  check_eq(mail_count(), 0u);
}

TEST("worker actor processes tasks") {
  auto worker = sys.spawn(actor_from_state<worker_state>);

  // 提交任务
  inject(work_atom_v, std::string{"task1"}).to(worker);
  expect<std::string>().with(std::string{"done: task1"}).from(worker).to(worker);

  // 验证任务计数
  inject(ping_atom_v).to(worker);
  expect<int32_t>().with(1).from(worker).to(worker);

  // 重置
  inject(reset_atom_v).to(worker);

  // 再次验证计数
  inject(ping_atom_v).to(worker);
  expect<int32_t>().with(0).from(worker).to(worker);

  check_eq(mail_count(), 0u);
}

// =============================================================================
// 4. 测试用例：使用 SCENARIO / GIVEN / WHEN / THEN BDD 风格
// =============================================================================

SCENARIO("two actors communicate with request/response") {
  GIVEN("an echo actor and a worker actor") {
    auto echo = sys.spawn(echo_actor);
    auto worker = sys.spawn(actor_from_state<worker_state>);

    WHEN("sending a ping to the echo actor") {
      inject(ping_atom_v).to(echo);

      THEN("the echo actor responds with pong") {
        expect<std::string>().with(std::string{"pong"}).from(echo).to(echo);
        check_eq(mail_count(), 0u);
      }
    }

    WHEN("sending a string to the echo actor") {
      inject(std::string{"hello"}).to(echo);

      THEN("the echo actor reverses the string") {
        expect<std::string>().with(std::string{"olleh"}).from(echo).to(echo);
        check_eq(mail_count(), 0u);
      }
    }

    WHEN("sending work to the worker actor") {
      inject(work_atom_v, std::string{"test-work"}).to(worker);

      THEN("the worker actor completes the task") {
        expect<std::string>()
          .with(std::string{"done: test-work"})
          .from(worker)
          .to(worker);
        check_eq(mail_count(), 0u);
      }
    }
  }
}

SCENARIO("time control with deterministic fixture") {
  GIVEN("an actor with delayed messages") {
    // 创建一个 actor，在收到 ping 后延迟发送 pong
    auto act = sys.spawn([](event_based_actor* self) -> behavior {
      return {
        [self](ping_atom) {
          // 延迟 5 秒后发送 pong 给自己
          self->mail(pong_atom_v).delay(5s).send(self);
        },
        [](pong_atom) {
          // pong received
        },
      };
    });

    WHEN("sending a ping") {
      inject(ping_atom_v).to(act);
      dispatch_messages();

      THEN("pong should not be delivered immediately") {
        check_eq(mail_count(), 1u); // pong 还在邮箱中
      }

      WHEN("advancing time by 5 seconds") {
        advance_time(5s);

        THEN("pong is delivered") {
          dispatch_messages();
          expect<pong_atom>().to(act);
          check_eq(mail_count(), 0u);
        }
      }
    }
  }
}

// =============================================================================
// 5. 使用 check_* 系列断言
// =============================================================================

TEST("check macros demonstration") {
  // 基本断言
  check(true);
  check_eq(42, 42);
  check_eq(std::string{"hello"}, std::string{"hello"});
  check_lt(1, 2);
  check_gt(2, 1);
  check_le(1, 1);
  check_ge(2, 1);
  check_ne(1, 2);

  // 条件断言 (require 失败会中止当前测试分支)
  require(true);
  require_eq(42, 42);
}

// =============================================================================
// 6. 使用 allow / disallow 测试消息是否存在
// =============================================================================

TEST("allow and disallow message checks") {
  auto act = sys.spawn(echo_actor);

  // 发送消息
  inject(std::string{"test"}).to(act);

  // allow: 允许但不强制消息匹配
  allow<std::string>().with(std::string{"tset"}).from(act).to(act);

  // 此时邮箱应该已空
  check_eq(mail_count(), 0u);

  // disallow: 断言消息不存在
  // 重新注入
  inject(ping_atom_v).to(act);
  expect<std::string>().with(std::string{"pong"}).from(act).to(act);
  check_eq(mail_count(), 0u);

  // 断言没有更多消息
  disallow<ping_atom>().to(act);
  disallow<std::string>().to(act);
}

// 入口
CAF_TEST_MAIN(id_block::test_demo)
