//
// Created by tin on 2026-11-26.
//


#pragma once

#include <type_traits>

namespace Hamster {

    // Strong typedef machinery

    template <typename E>
    constexpr auto enum_val(E e) {
        return static_cast<std::underlying_type_t<E>>(e);
    }
}
