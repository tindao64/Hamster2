//
// Created by tin on 2026-12-09.
//


#pragma once

#include <cassert>

#include "types.hpp"

namespace Hamster {
    class Bitset {
    public:
        /**
         * @param data Raw storage. must be aligned to 4 bytes
         */
        explicit Bitset(void *data)
            : data(static_cast<uint32_t *>(data)) {
            assert((uintptr_t)data % alignof(uint32_t) == 0);
        }

        bool get(const Index index) const {
            return data[index >> 5] & (1U << (index & 0x1F));
        }

        void set(const Index index) {
            data[index >> 5] |= (1U << (index & 0x1F));
        }

        void clear(const Index index) {
            data[index >> 5] &= ~(1U << (index & 0x1F));
        }

        uint32_t *get_raw() const {
            return data;
        }

    private:
        uint32_t *data;
    };
}
