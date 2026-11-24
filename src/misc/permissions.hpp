//
// Created by tin on 2026-11-23.
//


#pragma once
#include <cstdint>


namespace Hamster {
    struct Permissions {
        static constexpr uint8_t READ = 4, WRITE = 2, EXECUTE = 1;

        uint8_t perms;

        explicit(false) constexpr Permissions(const uint8_t perms)
            : perms(perms) {
        }

        inline constexpr bool check(const Permissions needed) const {
            return (perms & needed.perms) == needed.perms;
        }
    };
}
