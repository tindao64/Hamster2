//
// Created by Claude on 2026-12-14.
//

#include "unity.h"
#include "misc/defer.hpp"
#include "main.hpp"

using namespace Hamster;

namespace {
    int counter = 0;
    int order_log[8];
    int order_len = 0;

    void bump() {
        counter++;
    }

    void log_order(int v) {
        order_log[order_len++] = v;
    }

    int add(int a, int b) {
        return a + b;
    }

    void reset() {
        counter = 0;
        order_len = 0;
    }

    void early_return_helper(bool bail) {
        DEFER(d, counter++);
        if (bail) {
            return;
        }
        counter += 10;
    }

    void test_runs_at_scope_exit() {
        reset();
        {
            DEFER(d, counter++);
            TEST_ASSERT_EQUAL_INT(0, counter); // not run on declaration
        }
        TEST_ASSERT_EQUAL_INT(1, counter);
    }

    void test_single_statement_function_call() {
        reset();
        {
            DEFER(d, bump());
            TEST_ASSERT_EQUAL_INT(0, counter);
        }
        TEST_ASSERT_EQUAL_INT(1, counter);
    }

    void test_block_form() {
        reset();
        {
            DEFER(d, {
                      counter += 1;
                      counter *= 5;
                      counter -= 2;
                  });
            TEST_ASSERT_EQUAL_INT(0, counter);
        }
        TEST_ASSERT_EQUAL_INT(3, counter);
    }

    void test_commas_in_statement() {
        // Commas inside a call / block must not break the variadic macro
        reset();
        {
            DEFER(d, counter = add(2, 3));
            DEFER(e, { int x = add(1, 2), y = add(3, 4); counter += x + y; });
        }
        // e runs first (LIFO): counter = 10, then d: counter = 5
        TEST_ASSERT_EQUAL_INT(5, counter);
    }

    void test_cancel_prevents_run() {
        reset();
        {
            DEFER(d, counter++);
            d.cancel();
        }
        TEST_ASSERT_EQUAL_INT(0, counter);
    }

    void test_cancel_block_form() {
        reset();
        {
            DEFER(d, { counter++; counter++; });
            d.cancel();
        }
        TEST_ASSERT_EQUAL_INT(0, counter);
    }

    void test_cancel_twice_is_safe() {
        reset();
        {
            DEFER(d, counter++);
            d.cancel();
            d.cancel();
        }
        TEST_ASSERT_EQUAL_INT(0, counter);
    }

    void test_cancel_only_affects_own_defer() {
        reset();
        {
            DEFER(a, counter += 1);
            DEFER(b, counter += 10);
            a.cancel();
        }
        TEST_ASSERT_EQUAL_INT(10, counter);
    }

    void test_conditional_cancel() {
        reset();
        for (int i = 0; i < 4; i++) {
            DEFER(d, counter++);
            if (i % 2 == 0) {
                d.cancel();
            }
        }
        TEST_ASSERT_EQUAL_INT(2, counter);
    }

    void test_runs_exactly_once() {
        reset();
        {
            DEFER(d, counter++);
            TEST_ASSERT_EQUAL_INT(0, counter);
        }
        TEST_ASSERT_EQUAL_INT(1, counter);
        // Nothing else should fire later
        {
            int unrelated = 0;
            (void) unrelated;
        }
        TEST_ASSERT_EQUAL_INT(1, counter);
    }

    void test_lifo_order() {
        reset();
        {
            DEFER(a, log_order(1));
            DEFER(b, log_order(2));
            DEFER(c, log_order(3));
        }
        TEST_ASSERT_EQUAL_INT(3, order_len);
        TEST_ASSERT_EQUAL_INT(3, order_log[0]);
        TEST_ASSERT_EQUAL_INT(2, order_log[1]);
        TEST_ASSERT_EQUAL_INT(1, order_log[2]);
    }

    void test_early_return() {
        reset();
        early_return_helper(true);
        TEST_ASSERT_EQUAL_INT(1, counter);

        reset();
        early_return_helper(false);
        TEST_ASSERT_EQUAL_INT(11, counter);
    }

    void test_sees_value_at_scope_exit() {
        // Captured by reference: uses the final value, not the value at declaration
        int observed = -1;
        int x = 1;
        {
            DEFER(d, observed = x);
            x = 42;
        }
        TEST_ASSERT_EQUAL_INT(42, observed);
    }

    void test_modifies_outer_variable() {
        int x = 0;
        {
            DEFER(d, x = 7);
        }
        TEST_ASSERT_EQUAL_INT(7, x);
    }

    void test_runs_each_loop_iteration() {
        reset();
        for (int i = 0; i < 5; i++) {
            DEFER(d, counter++);
            TEST_ASSERT_EQUAL_INT(i, counter);
        }
        TEST_ASSERT_EQUAL_INT(5, counter);
    }

    void test_break_and_continue() {
        reset();
        for (int i = 0; i < 10; i++) {
            DEFER(d, counter++);
            if (i == 1) {
                continue;
            }
            if (i == 3) {
                break;
            }
        }
        // iterations 0, 1, 2, 3 each ran their defer
        TEST_ASSERT_EQUAL_INT(4, counter);
    }

    void test_nested_scopes() {
        reset();
        {
            DEFER(outer, log_order(1));
            {
                DEFER(inner, log_order(2));
                TEST_ASSERT_EQUAL_INT(0, order_len);
            }
            TEST_ASSERT_EQUAL_INT(1, order_len);
            TEST_ASSERT_EQUAL_INT(2, order_log[0]);
        }
        TEST_ASSERT_EQUAL_INT(2, order_len);
        TEST_ASSERT_EQUAL_INT(1, order_log[1]);
    }

    void test_same_name_in_separate_scopes() {
        reset();
        {
            DEFER(d, counter += 1);
        }
        {
            DEFER(d, counter += 10);
        }
        TEST_ASSERT_EQUAL_INT(11, counter);
    }

    void test_shadowing_in_nested_scope() {
        reset();
        {
            DEFER(d, log_order(1));
            {

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
                // ReSharper disable once CppDeclarationHidesLocal
                DEFER(d, log_order(2));// NOLINT(clang-diagnostic-shadow) shadows outer d
#pragma GCC diagnostic pop

                d.cancel(); // must cancel only the inner one
            }
        }
        TEST_ASSERT_EQUAL_INT(1, order_len);
        TEST_ASSERT_EQUAL_INT(1, order_log[0]);
    }

    void test_cancel_then_other_defers_still_run() {
        reset();
        {
            DEFER(a, log_order(1));
            DEFER(b, log_order(2));
            DEFER(c, log_order(3));
            b.cancel();
        }
        TEST_ASSERT_EQUAL_INT(2, order_len);
        TEST_ASSERT_EQUAL_INT(3, order_log[0]);
        TEST_ASSERT_EQUAL_INT(1, order_log[1]);
    }

    void test_not_run_before_cancel_window() {
        // Typical "rollback unless committed" pattern
        reset();
        auto transaction = [](bool commit) {
            DEFER(rollback, counter = -1);
            counter = 5;
            if (commit) {
                rollback.cancel();
            }
        };

        transaction(true);
        TEST_ASSERT_EQUAL_INT(5, counter);

        transaction(false);
        TEST_ASSERT_EQUAL_INT(-1, counter);
    }
}

void hamster_main() {
    UNITY_BEGIN();

    RUN_TEST(test_runs_at_scope_exit);
    RUN_TEST(test_single_statement_function_call);
    RUN_TEST(test_block_form);
    RUN_TEST(test_commas_in_statement);
    RUN_TEST(test_cancel_prevents_run);
    RUN_TEST(test_cancel_block_form);
    RUN_TEST(test_cancel_twice_is_safe);
    RUN_TEST(test_cancel_only_affects_own_defer);
    RUN_TEST(test_conditional_cancel);
    RUN_TEST(test_runs_exactly_once);
    RUN_TEST(test_lifo_order);
    RUN_TEST(test_early_return);
    RUN_TEST(test_sees_value_at_scope_exit);
    RUN_TEST(test_modifies_outer_variable);
    RUN_TEST(test_runs_each_loop_iteration);
    RUN_TEST(test_break_and_continue);
    RUN_TEST(test_nested_scopes);
    RUN_TEST(test_same_name_in_separate_scopes);
    RUN_TEST(test_shadowing_in_nested_scope);
    RUN_TEST(test_cancel_then_other_defers_still_run);
    RUN_TEST(test_not_run_before_cancel_window);

    UNITY_END();
}
