//
// Created by tin on 2026-11-26.
//


#pragma once
#include <cstdint>


namespace Hamster {
    enum class Error : uint8_t {
        NONE,
    };

    inline Error error = Error::NONE;
}
