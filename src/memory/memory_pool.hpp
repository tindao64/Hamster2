//
// Created by tin on 2026-11-29.
//


#pragma once

#include <cassert>

#include "types.hpp"
#include "misc/error.hpp"

namespace Hamster {
    template <typename T>
    requires std::is_trivial_v<T>
    class MemoryPool {
    public:
        struct Slot {
            union {
                Expect<Index> next_free_idx;
                T data;
            };
        };

        // first_free sets the first one, for reserving a few entries at
        // the start for whatever
        MemoryPool(void *storage, Size size_bytes, Index first_free = 0);

        MemoryPool(const MemoryPool &) = delete;
        MemoryPool &operator=(const MemoryPool &) = delete;

        Expect<T *> allocate();

        Expect<Index> allocate_index();

        void deallocate(T *obj);

        void deallocate_index(Index i);

        T *get_index(Index i);

        Size get_num_free() const;

        Slot *get_raw_slots() const {
            return slots;
        }

    private:
        // A forward linked intrusive allocator
        Slot *slots;
        Expect<Index> first_free_index;
        Size num_free;
    };

    template <typename T, Size NumSlots>
    class StaticMemoryPool : public MemoryPool<T> {
    public:
        StaticMemoryPool()
            : MemoryPool<T>(slots, NumSlots * sizeof(T)) {
        }

        Size num_allocated() const {
            return NumSlots - MemoryPool<T>::get_num_free();
        }

    private:
        struct alignas(T) Slot {
            uint8_t data[sizeof(T)];
        };
        Slot slots[NumSlots];
    };

    template<typename T> requires std::is_trivial_v<T>
    MemoryPool<T>::MemoryPool(void *storage, Size size_bytes, Index first_free) {
        assert((uintptr_t)storage % alignof(T) == 0);

        slots = static_cast<Slot *>(storage);
        first_free_index = first_free;
        num_free = size_bytes / sizeof(T);

        assert(first_free < num_free);

        for (Index i = first_free; i < num_free - 1; ++i) {
            slots[i].next_free_idx = i + 1;
        }
        slots[num_free - 1].next_free_idx = {};
    }

    template<typename T> requires std::is_trivial_v<T>
    Expect<T *> MemoryPool<T>::allocate() {
        if (!first_free_index.is_ok()) {
            return Error::NOMEM;
        }

        Index slot_index = first_free_index;

        Slot &slot = slots[slot_index];

        first_free_index = slot.next_free_idx;

        --num_free;

        return &slot.data;
    }

    template<typename T> requires std::is_trivial_v<T>
    Expect<Index> MemoryPool<T>::allocate_index() {
        Expect<T *> obj = allocate();
        if (!obj.is_ok()) {
            return error;
        }

        return obj - &slots[0].data;
    }

    template<typename T> requires std::is_trivial_v<T>
    void MemoryPool<T>::deallocate_index(Index i) {
        deallocate(&slots[0].data + i);
    }

    template<typename T> requires std::is_trivial_v<T>
    T *MemoryPool<T>::get_index(Index i) {
        return &slots[i].data;
    }

    template<typename T> requires std::is_trivial_v<T>
    void MemoryPool<T>::deallocate(T *obj) {
        if (!obj) {
            return;
        }

        Slot &slot = *reinterpret_cast<Slot *>(obj);

        slot.next_free_idx = first_free_index;
        first_free_index = &slot - slots;

        ++num_free;
    }

    template<typename T> requires std::is_trivial_v<T>
    Size MemoryPool<T>::get_num_free() const {
        return num_free;
    }
}
