//
// Created by tin on 2026-12-14.
//


#pragma once
#include <utility>

namespace Hamster {
    template <std::invocable F>
    class Defer {
    public:
        F func;
        bool active = true;

        ~Defer() {
            if (active) {
                func();
            }
        }

        void cancel() {
            active = false;
        }
    };


#define CONCAT_IMPL(a, b) a##b
#define CONCAT(a, b) CONCAT_IMPL(a, b)

#define DEFER(name, ...) ::Hamster::Defer (name){[&]{__VA_ARGS__;}}

}
