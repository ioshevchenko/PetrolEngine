#ifndef PETROLENGINE_BINARYREADER_HPP
#define PETROLENGINE_BINARYREADER_HPP

#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <type_traits>

namespace core::package {
    // Reads a trivially-copyable value of type T from `data` at byte `offset`.
    // Uses memcpy: safe regardless of alignment, optimized to a single load.
    template<typename T>
    T read_at(std::span<const uint8_t> data, size_t offset) {
        static_assert(std::is_trivially_copyable_v<T>,
                      "read_at<T>: T must be trivially copyable");

        if (offset + sizeof(T) > data.size()) {
            throw std::out_of_range("read_at: offset out of bounds");
        }

        T value;
        std::memcpy(&value, data.data() + offset, sizeof(T));
        return value;
    }

}

#endif