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
}
