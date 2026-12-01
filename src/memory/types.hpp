//
// Created by tin on 2026-12-01.
//


#pragma once

#include <cstdint>

#include "misc/types.hpp"


namespace Hamster {
    // Page IDs, shifted by some number of bits
    // e.g. page at address 0x1000 would have ID 1
    enum class PhysicalPageID : uint32_t {};
    enum class VirtualPageID : uint32_t {};

    // No physical address, since we want to be reasonably portable

    enum class VirtualAddress : uint32_t {};

    enum class Offset : int32_t {};
    using SSize = Offset;

    constexpr VirtualAddress operator+(const VirtualAddress addr, const Offset offset) {
        return VirtualAddress{enum_val(addr) + enum_val(offset)};
    }

    constexpr VirtualAddress operator-(const VirtualAddress addr, const Offset offset) {
        return VirtualAddress{enum_val(addr) - enum_val(offset)};
    }

    constexpr Offset operator-(const VirtualAddress lhs, const VirtualAddress rhs) {
        return Offset{static_cast<int32_t>(enum_val(lhs) - enum_val(rhs))};
    }

    constexpr Offset operator+(const Offset lhs, const Offset rhs) {
        return Offset{enum_val(lhs) + enum_val(rhs)};
    }

    constexpr Offset operator-(const Offset lhs, const Offset rhs) {
        return Offset{enum_val(lhs) - enum_val(rhs)};
    }
}
