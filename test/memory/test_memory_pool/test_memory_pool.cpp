//
// Created by tin on 2026-12-01.
//

#include <unity.h>
#include "memory/memory_pool.hpp"
#include "main.hpp"

using namespace Hamster;

namespace {
    void test_basic_alloc() {
        StaticMemoryPool<int, 10> pool;

        TEST_ASSERT_EQUAL(0, pool.num_allocated());

        Expect<int *> int1 = pool.allocate();

        TEST_ASSERT_EQUAL(1, pool.num_allocated());

        Expect<int *> int2 = pool.allocate();

        TEST_ASSERT_EQUAL(2, pool.num_allocated());

        Expect<int *> int3 = pool.allocate();

        TEST_ASSERT_EQUAL(3, pool.num_allocated());

        TEST_ASSERT_TRUE(int1.is_ok());
        TEST_ASSERT_TRUE(int2.is_ok());
        TEST_ASSERT_TRUE(int3.is_ok());

        *int1 = 1;
        *int2 = 2;
        *int3 = 3;

        TEST_ASSERT_EQUAL(1, *int1);
        TEST_ASSERT_EQUAL(2, *int2);
        TEST_ASSERT_EQUAL(3, *int3);

        pool.deallocate(int2);

        TEST_ASSERT_EQUAL(2, pool.num_allocated());
        TEST_ASSERT_EQUAL(1, *int1);
        TEST_ASSERT_EQUAL(3, *int3);

        pool.deallocate(int1);

        TEST_ASSERT_EQUAL(1, pool.num_allocated());
        TEST_ASSERT_EQUAL(3, *int3);

        pool.deallocate(int3);

        TEST_ASSERT_EQUAL(0, pool.num_allocated());
    }

    void test_fill() {
        StaticMemoryPool<uint64_t, 10> pool;

        TEST_ASSERT_EQUAL(0, pool.num_allocated());

        for (int i = 0; i < 10; ++i) {
            (void)pool.allocate();
        }

        TEST_ASSERT_EQUAL(10, pool.num_allocated());

        Expect<uint64_t *> val = pool.allocate();

        TEST_ASSERT_FALSE(val.is_ok());
    }
}

void hamster_main() {
    UNITY_BEGIN();

    RUN_TEST(test_basic_alloc);
    RUN_TEST(test_fill);

    UNITY_END();
}
