//
// Created by tin on 2026-11-23.
//


#pragma once
#include <cstddef>
#include <type_traits>


namespace Hamster {
    /**
     * Returns either const void or void, depending on the const-ness of T
     * @tparam T The type to get the constness from
     */
    template <typename T>
    using MatchConstVoid = std::conditional_t<std::is_void_v<T>, const void, void>;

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
         * Convert this pointer into a pointer of raw bytes
         */
        virtual explicit(false) operator Pointer<MatchConstVoid<T>>() = 0;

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
         * Convert this pointer into a pointer of raw bytes
         */
        virtual explicit(false) operator Pointer<MatchConstVoid<T>>() = 0;

        /**
         * Access an element at index
         *
         * Undefined if `idx >= size()`
         *
         * @param idx The index of the element to get
         * @return The element
         */
        inline T &operator[](std::size_t idx) const {
            return access(idx);
        }

        virtual T &access(std::size_t idx) const {
            return *get(idx);
        }

        /**
         * Get a pointer to an element
         *
         * Undefined if `idx >= size()`
         * @param idx The index
         * @return A pointer to the element
         */
        virtual Pointer<T> get(std::size_t idx) const = 0;
    };


    template<>
    class Pointer<const void> {
    public:
        virtual ~Pointer() = default;

        // e.g. null
        virtual bool is_valid() const = 0;


        /**
         * @return The amount of valid bytes that this pointer points to
         */
        virtual std::size_t size() const = 0;


        /**
         * Read into a buffer
         * @param buf The buffer to fill
         * @param n_bytes The number of bytes to read
         * @param pos The position in this pointer to read from. NOT
         *  the position in the buffer to fill!
         */
        virtual void read(void *buf, std::size_t n_bytes, std::size_t pos = 0) const = 0;
    };

    template<>
    class Pointer<void> : public Pointer<const void> {
    public:
        /**
         * Write some data
         * @param buf The buffer of data to read from
         * @param n_bytes The number of bytes to write
         * @param pos The position in this to write into, not the position
         *  of the buffer.
         */
        virtual void write(const void *buf, std::size_t n_bytes, std::size_t pos = 0) const = 0;
    };
}
