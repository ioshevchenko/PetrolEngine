#ifndef PETROLENGINE_FNVHASH_HPP
#define PETROLENGINE_FNVHASH_HPP
#include <cstdint>
#include <string_view>

constexpr uint32_t FNV_PRIME = 16777619u;
constexpr uint32_t FNV_OFFSET_BASIS = 2166136261u;

constexpr char to_lower_ascii(char c) {
    if (c >= 'A' && c <= 'Z')
        return c + ('a' - 'A');
    return c;
}

constexpr uint32_t fnv_hash(std::string_view str) {
    uint32_t hash = FNV_OFFSET_BASIS;

    for (char c : str) {
        char lower_c = to_lower_ascii(c);

        hash ^= static_cast<uint8_t>(lower_c);
        hash *= FNV_PRIME;
    }

    return hash;
}

#endif
