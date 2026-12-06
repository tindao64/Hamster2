//
// Created by tin on 2026-11-23.
//


#pragma once
#include <cstdint>


namespace Hamster {
    class [[nodiscard]] Permissions {
        uint8_t perms;

    public:
        static const Permissions READ, WRITE, EXECUTE;
        static const Permissions RW, RX, RO, RWX;


        explicit(false) constexpr Permissions(const uint8_t perms)
            : perms(perms & 7) {
        }

        explicit(false) constexpr operator uint8_t() const {
            return perms;
        }

        constexpr Permissions &operator|=(const Permissions other) {
            perms |= other.perms;
            return *this;
        }

        constexpr friend Permissions operator|(Permissions a, Permissions b) {
            return a.perms | b.perms;
        }

        constexpr Permissions &operator&=(const Permissions other) {
            perms &= other.perms;
            return *this;
        }

        constexpr friend Permissions operator&(Permissions a, Permissions b) {
            return a.perms & b.perms;
        }

        constexpr Permissions operator~() const {
            return ~perms & 7;
        }

        [[nodiscard]] constexpr bool check(const Permissions needed) const {
            return (perms & needed.perms) == needed.perms;
        }

        constexpr Permissions with(Permissions other) const {
            return *this | other;
        }

        constexpr Permissions &set(Permissions other) {
            return *this |= other;
        }

        constexpr Permissions without(Permissions other) const {
            return *this & ~other;
        }

        constexpr Permissions &clear(Permissions other) {
            return *this &= ~other;
        }
    };

    constexpr Permissions Permissions::READ = 4;
    constexpr Permissions Permissions::WRITE = 2;
    constexpr Permissions Permissions::EXECUTE = 1;

    constexpr Permissions Permissions::RO = READ;
    constexpr Permissions Permissions::RW = READ | WRITE;
    constexpr Permissions Permissions::RX = READ | EXECUTE;
    constexpr Permissions Permissions::RWX = READ | WRITE | EXECUTE;
}
