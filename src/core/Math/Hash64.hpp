#ifndef PETROLENGINE_HASH64_H
#define PETROLENGINE_HASH64_H
#include <cstdint>
#include <string>

namespace core::math {
    class Hash64 {
    public:
        static uint64_t hash(const uint8_t* k, uint64_t length, uint64_t level);
        static uint64_t hashString(const std::string& input, uint64_t level);
        static uint64_t swapBytes(uint64_t value);
    private:
        static void mix64(uint64_t &a, uint64_t &b, uint64_t &c);
    };
}

#endif