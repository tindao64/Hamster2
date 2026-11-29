//
// Created by tin on 2026-11-28.
//

#include "main.hpp"
#include <unity.h>

#include "misc/error.hpp"
#include "misc/types.hpp"

using namespace Hamster;

namespace {
    Expect<int> div(int a, int b) {
        if (b == 0) {
            return Error::INVAL;
        }

        return a / b;
    }

    Expect<const char *> first_slash(const char *s) {
        if (!s) {
            return Error::INVAL;
        }

        for (const char *it = s; *it; ++it) {
            if (*it == '/') {
                return it;
            }
        }

        return {};
    }

    Expect<int> calc_double(int val) {
        Expect<int> res;

        if (val < 0) {
            error = Error::INVAL;
            goto err;
        }

        res = val * 2;

        return res;

    err:
        return error;
    }

    Expect<> do_something(bool should_error) {
        if (should_error) {
            return Error::AGAIN;
        }

        return {};
    }

    struct Tester {
        int a, b, sum;
    };

    Expect<Tester *> add(Tester *tester) {
        tester->sum = tester->a + tester->b;
        return tester;
    }


    void test_div() {
        auto quo = div(10, 2);
        TEST_ASSERT_TRUE(quo.is_ok());
        TEST_ASSERT_EQUAL(5, quo);

        quo = div(10, 0);
        TEST_ASSERT_FALSE(quo.is_ok());
        TEST_ASSERT_EQUAL(-1, quo);
    }

    void test_first_slash() {
        char text[] = "Lorem Ipsum Dolor Amet";

        TEST_ASSERT_FALSE(first_slash(text).is_ok());

        text[4] = '/';
        TEST_ASSERT_TRUE(first_slash(text).is_ok());

        Expect<const char *> x = first_slash(text);

        TEST_ASSERT_EQUAL_PTR(text + 4, static_cast<const char *>(x));
    }

    void test_double() {
        auto x = calc_double(3);

        TEST_ASSERT_EQUAL(6, x);

        x = calc_double(6);
        TEST_ASSERT_EQUAL(12, x);

        TEST_ASSERT_FALSE(calc_double(-1).is_ok());
        TEST_ASSERT_FALSE(calc_double(-7).is_ok());

        x = calc_double(-123);
        TEST_ASSERT_EQUAL(-1, x);
    }

    void test_something() {
        TEST_ASSERT_FALSE(do_something(true).is_ok());
        TEST_ASSERT_EQUAL(Error::AGAIN, error);
        TEST_ASSERT_TRUE(do_something(false).is_ok());
    }

    void test_struct() {
        Tester tester;

        tester.a = 1;
        tester.b = 2;

        Expect<Tester *> res = add(&tester);

        TEST_ASSERT_TRUE(res.is_ok());
        TEST_ASSERT_EQUAL(3, tester.sum);
        TEST_ASSERT_EQUAL(1, res->a);
        TEST_ASSERT_EQUAL(2, res->b);
        TEST_ASSERT_EQUAL(3, res->sum);
    }
}

void hamster_main() {
    UNITY_BEGIN();

    RUN_TEST(test_div);
    RUN_TEST(test_first_slash);
    RUN_TEST(test_double);
    RUN_TEST(test_something);
    RUN_TEST(test_struct);

    UNITY_END();
}
