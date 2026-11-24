//
// Created by tin on 2026-11-24.
//


#pragma once
#include "pointer.hpp"

namespace Hamster {
    template <typename T>
    class NativePointer : public Pointer<T> {
    public:

        explicit(false) NativePointer(T *ptr = nullptr)
            : ptr(ptr) {
        }

        ~NativePointer() override = default;

        T &get() const override {
            return *ptr;
        }

    private:
        T *ptr;
    };

    template <typename T>
    class NativePointer<T[]> : public Pointer<T[]> {
    public:
        explicit(false) NativePointer(T *arr, std::size_t size)
            : arr(arr), length(size) {
        }

        ~NativePointer() override = default;

        std::size_t size() const override {
            return length;
        }

        T &access(std::size_t idx) override {
            return arr[idx];
        }

        NativePointer<T> get(std::size_t idx) override {
            return &arr[idx];
        }

    private:
        T *arr;
        std::size_t length;
    };
} // Hamster
