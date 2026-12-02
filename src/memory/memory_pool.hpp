//
// Created by tin on 2026-11-29.
//


#pragma once

#include <cassert>

#include "types.hpp"
#include "misc/error.hpp"

namespace Hamster {
    template <typename T, Size NumSlots>
    requires std::is_trivial_v<T>
    class MemoryPool {
        static_assert(NumSlots > 0);

        struct Slot {
            union {
                Expect<Offset> next_free_idx = 0;
                T data;
            };
        };

    public:
        MemoryPool();

        MemoryPool(const MemoryPool &) = delete;
        MemoryPool &operator=(const MemoryPool &) = delete;

        Expect<T *> allocate();

        void deallocate(T *obj);

        Size num_allocated() const;

    private:
        Slot slots[NumSlots];
        Expect<Offset> first_free_index;
        Size allocated;

        void init_slots();
    };

    template<typename T, Size NumSlots> requires std::is_trivial_v<T>
    MemoryPool<T, NumSlots>::MemoryPool()
        : allocated(0) {
        init_slots();
    }

    template<typename T, Size NumSlots> requires std::is_trivial_v<T>
    Expect<T *> MemoryPool<T, NumSlots>::allocate() {
        if (!first_free_index.is_ok()) {
            return Error::NOMEM;
        }

        Offset slot_index = first_free_index;

        Slot &slot = slots[slot_index];

        first_free_index = slot.next_free_idx;

        ++allocated;

        return &slot.data;
    }

    template<typename T, Size NumSlots> requires std::is_trivial_v<T>
    void MemoryPool<T, NumSlots>::deallocate(T *obj) {
        if (!obj) {
            return;
        }

        assert(static_cast<void *>(obj) >= slots && static_cast<void *>(obj) < slots + NumSlots);

        Slot &slot = *reinterpret_cast<Slot *>(obj);

        slot.next_free_idx = first_free_index;
        first_free_index = &slot - slots;

        --allocated;
    }

    template<typename T, Size NumSlots> requires std::is_trivial_v<T>
    Size MemoryPool<T, NumSlots>::num_allocated() const {
        return allocated;
    }

    template<typename T, Size NumSlots> requires std::is_trivial_v<T>
    void MemoryPool<T, NumSlots>::init_slots() {
        for (Offset i = 0; i < NumSlots - 1; ++i) {
            slots[i].next_free_idx = i + 1;
        }

        slots[NumSlots - 1].next_free_idx = {};
        first_free_index = 0;
    }
}
