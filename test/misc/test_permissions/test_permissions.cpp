//
// Created by tin on 2026-11-29.
//

#include "unity.h"
#include "misc/permissions.hpp"
#include "main.hpp"

using namespace Hamster;

namespace {
    void test_check() {
        Permissions a = Permissions::READ | Permissions::WRITE;

        TEST_ASSERT_TRUE(a.check(Permissions::READ));
        TEST_ASSERT_TRUE(a.check(Permissions::WRITE));
        TEST_ASSERT_FALSE(a.check(Permissions::EXECUTE));

        a = Permissions::READ | Permissions::EXECUTE;

        TEST_ASSERT_TRUE(a.check(Permissions::READ));
        TEST_ASSERT_FALSE(a.check(Permissions::WRITE));
        TEST_ASSERT_TRUE(a.check(Permissions::EXECUTE));

        a = Permissions::READ;

        TEST_ASSERT_TRUE(a.check(Permissions::READ));
        TEST_ASSERT_FALSE(a.check(Permissions::WRITE));
        TEST_ASSERT_FALSE(a.check(Permissions::EXECUTE));
    }

    void test_bitwise() {
        TEST_ASSERT_NOT_EQUAL(Permissions::READ, Permissions::WRITE);
        TEST_ASSERT_NOT_EQUAL(Permissions::WRITE, Permissions::EXECUTE);
        TEST_ASSERT_NOT_EQUAL(Permissions::READ, Permissions::EXECUTE);

        TEST_ASSERT_EQUAL(6, Permissions::READ | Permissions::WRITE);
        TEST_ASSERT_EQUAL(4, Permissions::READ);
        TEST_ASSERT_EQUAL(3, Permissions::WRITE | Permissions::EXECUTE);
        TEST_ASSERT_EQUAL(5, Permissions::READ | Permissions::EXECUTE);

        TEST_ASSERT_EQUAL(Permissions::EXECUTE, ~(Permissions::READ | Permissions::WRITE));
    }

    void test_set_clear() {
        TEST_ASSERT_EQUAL(Permissions::READ, Permissions::RW.without(Permissions::WRITE));
        TEST_ASSERT_EQUAL(Permissions::WRITE, Permissions::RWX.without(Permissions::RX));

        Permissions p = Permissions::RW;

        p.set(Permissions::EXECUTE);
        TEST_ASSERT_EQUAL(Permissions::RWX, p);
        p.set(Permissions::EXECUTE);
        TEST_ASSERT_EQUAL(Permissions::RWX, p);

        p.clear(Permissions::RX);
        TEST_ASSERT_EQUAL(Permissions::WRITE, p);
        p.clear(Permissions::RX);
        TEST_ASSERT_EQUAL(Permissions::WRITE, p);
    }
}

void hamster_main() {
    UNITY_BEGIN();

    RUN_TEST(test_check);
    RUN_TEST(test_bitwise);
    RUN_TEST(test_set_clear);

    UNITY_END();
}
