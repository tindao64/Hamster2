//
// Created by tin on 2026-11-26.
//


#pragma once
#include <concepts>
#include <cstdint>
#include <type_traits>


namespace Hamster {
    enum class Error : uint8_t {
        NONE,
    };

    inline Error error = Error::NONE;


    // a few more-readable returns that serve static analysis


    template <typename T>
    inline constexpr T error_val;

    template <typename T>
    requires std::is_integral_v<T>
    inline constexpr T error_val<T> = static_cast<T>(-1);

    template <typename T>
    requires std::is_pointer_v<T>
    inline constexpr T error_val<T> = nullptr;

    // placeholder
    template <>
    inline constexpr uint8_t error_val<void> = -1;

    template <typename T = void, auto ErrorVal = error_val<T>>
    struct [[nodiscard]] Expect {
        inline static constexpr T error_val = ErrorVal;

        T data;

        Expect() = default;

        explicit(false) Expect(const Error err)
            : data(ErrorVal) {
            error = err;
        }

        explicit(false) constexpr Expect(T data)
            : data(data) {
        }

        explicit(false) constexpr operator T() {
            return data;
        }

        bool is_error() {
            return data == ErrorVal;
        }

        Error get_error() {
            if (!is_error()) {
                return Error::NONE;
            }

            return error;
        }
    };

    template <auto ErrorVal>
    struct [[nodiscard]] Expect<void, ErrorVal> : Expect<int8_t> {
    };
}
