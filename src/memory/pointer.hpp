//
// Created by tin on 2026-11-23.
//


#pragma once
#include <cstddef>


namespace Hamster {
    template <typename T>
    class Pointer {
    public:
        virtual ~Pointer() = default;

        /**
         * Check if the pointer is valid or not, e.g. whether it's null
         *
         * @return whether the pointer is valid
         */
        virtual bool is_valid() const = 0;

        /**
         * Get the pointed to object.
         *
         * Undefined if the pointer is null
         *
         * @return The object
         */
        inline T &operator*() const {
            return get();
        }
        inline T *operator->() const {
            return &get();
        }

        virtual T &get() const = 0;
    };

    template <typename T>
    class Pointer<T[]> {
        public:

        virtual ~Pointer() = default;

        /**
         * get the size of the array (maybe zero)
         *
         * @return the size of the array
         */
        virtual std::size_t size() const = 0;

        /**
         * Access an element at index
         *
         * Undefined if `idx >= size()`
         *
         * @param idx The index of the element to get
         * @return The element
         */
        inline T &operator[](std::size_t idx) {
            return access(idx);
        }

        virtual T &access(std::size_t idx) {
            return *get(idx);
        }

        /**
         * Get a pointer to an element
         *
         * Undefined if `idx >= size()`
         * @param idx The index
         * @return A pointer to the element
         */
        virtual Pointer<T> get(std::size_t idx) = 0;
    };

    template <typename T, std::size_t Size>
    class Pointer<T[Size]> : public Pointer<T[]> {
    public:
        std::size_t size() const override final {
            return Size;
        }
    };
}
