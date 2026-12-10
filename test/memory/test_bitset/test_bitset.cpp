//
// Created by Claude on 2026-12-10.
// (tweaked a bit by tin)
//

#include "unity.h"
#include "main.hpp"

#include <cstdint>
#include <cstring>

#include "memory/bitset.hpp"

using namespace Hamster;

namespace {
    constexpr size_t WORDS = 4;
    constexpr size_t BITS = WORDS * 32;

    void test_initially_clear() {
        uint32_t buf[WORDS] = {};
        const Bitset b(buf);

        for (Index i = 0; i < BITS; i++) {
            TEST_ASSERT_FALSE(b.get(i));
        }
    }

    void test_set_get() {
        uint32_t buf[WORDS] = {};

        Bitset b(buf);

        b.set(5);
        TEST_ASSERT_TRUE(b.get(5));
        TEST_ASSERT_FALSE(b.get(4));
        TEST_ASSERT_FALSE(b.get(6));
    }

    void test_clear() {
        uint32_t buf[WORDS] = {};
        Bitset b(buf);

        b.set(10);
        TEST_ASSERT_TRUE(b.get(10));
        b.clear(10);
        TEST_ASSERT_FALSE(b.get(10));
    }

    void test_idempotent() {
        uint32_t buf[WORDS] = {};
        Bitset b(buf);

        b.set(7);
        b.set(7);
        TEST_ASSERT_TRUE(b.get(7));

        b.clear(7);
        b.clear(7);
        TEST_ASSERT_FALSE(b.get(7));

        // Clearing a bit that was never set must not set it
        b.clear(20);
        TEST_ASSERT_FALSE(b.get(20));
    }

    void test_independent_bits() {
        uint32_t buf[WORDS] = {};
        Bitset b(buf);

        b.set(1);
        b.set(3);
        b.set(33);
        b.set(100);

        TEST_ASSERT_TRUE(b.get(1));
        TEST_ASSERT_TRUE(b.get(3));
        TEST_ASSERT_TRUE(b.get(33));
        TEST_ASSERT_TRUE(b.get(100));

        b.clear(3);

        TEST_ASSERT_TRUE(b.get(1));
        TEST_ASSERT_FALSE(b.get(3));
        TEST_ASSERT_TRUE(b.get(33));
        TEST_ASSERT_TRUE(b.get(100));
    }

    void test_word_boundaries() {
        uint32_t buf[WORDS] = {};
        Bitset b(buf);

        b.set(31);
        TEST_ASSERT_TRUE(b.get(31));
        TEST_ASSERT_FALSE(b.get(30));
        TEST_ASSERT_FALSE(b.get(32));

        b.set(32);
        TEST_ASSERT_TRUE(b.get(32));
        TEST_ASSERT_TRUE(b.get(31));

        b.clear(31);
        TEST_ASSERT_FALSE(b.get(31));
        TEST_ASSERT_TRUE(b.get(32));

        b.set(BITS - 1);
        TEST_ASSERT_TRUE(b.get(BITS - 1));
        TEST_ASSERT_FALSE(b.get(BITS - 2));
    }

    void test_all_bits() {
        uint32_t buf[WORDS] = {};
        Bitset b(buf);

        for (Index i = 0; i < BITS; i++) {
            b.set(i);
        }
        for (Index i = 0; i < BITS; i++) {
            TEST_ASSERT_TRUE(b.get(i));
        }
        for (Index i = 0; i < WORDS; i++) {
            TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFF, buf[i]);
        }

        for (Index i = 0; i < BITS; i++) {
            b.clear(i);
        }
        for (Index i = 0; i < WORDS; i++) {
            TEST_ASSERT_EQUAL_HEX32(0, buf[i]);
        }
    }

    void test_get_raw_pointer() {
        uint32_t buf[WORDS] = {};
        const Bitset b(buf);

        TEST_ASSERT_EQUAL_PTR(buf, b.get_raw());
    }

    void test_raw_layout() {
        uint32_t buf[WORDS] = {};
        Bitset b(buf);

        b.set(0);
        TEST_ASSERT_EQUAL_HEX32(0x1, b.get_raw()[0]);

        b.set(31);
        TEST_ASSERT_EQUAL_HEX32(0x80000001, b.get_raw()[0]);

        b.set(32);
        TEST_ASSERT_EQUAL_HEX32(0x80000001, b.get_raw()[0]);
        TEST_ASSERT_EQUAL_HEX32(0x1, b.get_raw()[1]);

        b.clear(0);
        TEST_ASSERT_EQUAL_HEX32(0x80000000, b.get_raw()[0]);
    }

    void test_preexisting_data() {
        alignas(4) uint32_t buf[WORDS] = {0x00000005, 0x80000000, 0, 0};
        Bitset b(buf);

        TEST_ASSERT_TRUE(b.get(0));
        TEST_ASSERT_FALSE(b.get(1));
        TEST_ASSERT_TRUE(b.get(2));
        TEST_ASSERT_TRUE(b.get(63));
        TEST_ASSERT_FALSE(b.get(62));
    }
}

void hamster_main() {
    UNITY_BEGIN();

    RUN_TEST(test_initially_clear);
    RUN_TEST(test_set_get);
    RUN_TEST(test_clear);
    RUN_TEST(test_idempotent);
    RUN_TEST(test_independent_bits);
    RUN_TEST(test_word_boundaries);
    RUN_TEST(test_all_bits);
    RUN_TEST(test_get_raw_pointer);
    RUN_TEST(test_raw_layout);
    RUN_TEST(test_preexisting_data);

    UNITY_END();
}
