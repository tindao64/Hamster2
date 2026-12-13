//
// Created by tin on 2026-12-11.
//


#pragma once
#include <cstdlib>

namespace Hamster {
    [[noreturn]] inline void panic(const char *msg) {
        // TODO real panic

        (void)msg;

        while (true) {
            abort();
        }
    }

    // This is for really important stuff that should absolutely abort
    // regardless of whether it's a debug or production build
    //
    // For others, just use `assert` macro
    inline void assert_panic(const bool condition, const char *msg = "Assertion failed!") {
        if (!condition) [[unlikely]] {
            panic(msg);
        }
    }
}
