#include "Hash64.hpp"
#include "core/Idstring.hpp"

namespace core::math {
    uint64_t Hash64::hash(const uint8_t *k, const uint64_t length, const uint64_t level) {
        uint64_t len = length;
        uint64_t a = level, b = level;
        uint64_t c = 0x9e3779b97f4a7c13;

        int32_t lenX = 0;

        while (len >= 24) {
            a += k[lenX + 0] + (static_cast<uint64_t>(k[lenX + 1]) << 8) + (static_cast<uint64_t>(k[lenX + 2]) << 16) +
                    (static_cast<uint64_t>(k[lenX + 3]) << 24)
                    + (static_cast<uint64_t>(k[lenX + 4]) << 32) + (static_cast<uint64_t>(k[lenX + 5]) << 40) + (static_cast<uint64_t>(k[lenX + 6]) << 48) +
                    (static_cast<uint64_t>(k[lenX + 7]) << 56);
            b += k[lenX + 8] + (static_cast<uint64_t>(k[lenX + 9]) << 8) + (static_cast<uint64_t>(k[lenX + 10]) << 16) +
                    (static_cast<uint64_t>(k[lenX + 11]) << 24)
                    + (static_cast<uint64_t>(k[lenX + 12]) << 32) + (static_cast<uint64_t>(k[lenX + 13]) << 40) +
                    (static_cast<uint64_t>(k[lenX + 14]) << 48) +
                    (static_cast<uint64_t>(k[lenX + 15]) << 56);
            c += k[lenX + 16] + (static_cast<uint64_t>(k[lenX + 17]) << 8) + (static_cast<uint64_t>(k[lenX + 18]) << 16) +
                    (static_cast<uint64_t>(k[lenX + 19]) << 24)
                    + (static_cast<uint64_t>(k[lenX + 20]) << 32) + (static_cast<uint64_t>(k[lenX + 21]) << 40) +
                    (static_cast<uint64_t>(k[lenX + 22]) << 48) +
                    (static_cast<uint64_t>(k[lenX + 23]) << 56);
            mix64(a, b, c);
            lenX += 24;
            len -= 24;
        }

        c += length;

        if (len <= 23) {
            while (len > 0) {
                switch (len) {
                    case 23:
                        c += static_cast<uint64_t>(k[lenX + 22]) << 56;
                        break;
                    case 22:
                        c += static_cast<uint64_t>(k[lenX + 21]) << 48;
                        break;
                    case 21:
                        c += static_cast<uint64_t>(k[lenX + 20]) << 40;
                        break;
                    case 20:
                        c += static_cast<uint64_t>(k[lenX + 19]) << 32;
                        break;
                    case 19:
                        c += static_cast<uint64_t>(k[lenX + 18]) << 24;
                        break;
                    case 18:
                        c += static_cast<uint64_t>(k[lenX + 17]) << 16;
                        break;
                    case 17:
                        c += static_cast<uint64_t>(k[lenX + 16]) << 8;
                        break;
                    /* the first byte of c is reserved for the length */
                    case 16:
                        b += static_cast<uint64_t>(k[lenX + 15]) << 56;
                        break;
                    case 15:
                        b += static_cast<uint64_t>(k[lenX + 14]) << 48;
                        break;
                    case 14:
                        b += static_cast<uint64_t>(k[lenX + 13]) << 40;
                        break;
                    case 13:
                        b += static_cast<uint64_t>(k[lenX + 12]) << 32;
                        break;
                    case 12:
                        b += static_cast<uint64_t>(k[lenX + 11]) << 24;
                        break;
                    case 11:
                        b += static_cast<uint64_t>(k[lenX + 10]) << 16;
                        break;
                    case 10:
                        b += static_cast<uint64_t>(k[lenX + 9]) << 8;
                        break;
                    case 9:
                        b += static_cast<uint64_t>(k[lenX + 8]);
                        break;
                    case 8:
                        a += static_cast<uint64_t>(k[lenX + 7]) << 56;
                        break;
                    case 7:
                        a += static_cast<uint64_t>(k[lenX + 6]) << 48;
                        break;
                    case 6:
                        a += static_cast<uint64_t>(k[lenX + 5]) << 40;
                        break;
                    case 5:
                        a += static_cast<uint64_t>(k[lenX + 4]) << 32;
                        break;
                    case 4:
                        a += static_cast<uint64_t>(k[lenX + 3]) << 24;
                        break;
                    case 3:
                        a += static_cast<uint64_t>(k[lenX + 2]) << 16;
                        break;
                    case 2:
                        a += static_cast<uint64_t>(k[lenX + 1]) << 8;
                        break;
                    case 1:
                        a += static_cast<uint64_t>(k[lenX + 0]);
                        break;
                        /* case 0: nothing left to add */
                }

                len--;
            }
        }

        mix64(a, b, c);

        return c;
    }

    uint64_t Hash64::hashString(const std::string &input, const uint64_t level) {
        const auto *bytes = reinterpret_cast<const uint8_t *>(input.data());
        const auto length = input.size();

        const uint64_t result = hash(bytes, length, level);
        if (level == 0 && !input.empty() && input.size() <= 192)
            core::Idstring::intern(result, input);
        return result;
    }

    void Hash64::mix64(uint64_t &a, uint64_t &b, uint64_t &c) {
        a -= b; a -= c; a ^= c >> 43;
        b -= c; b -= a; b ^= a << 9;
        c -= a; c -= b; c ^= b >> 8;
        a -= b; a -= c; a ^= c >> 38;
        b -= c; b -= a; b ^= a << 23;
        c -= a; c -= b; c ^= b >> 5;
        a -= b; a -= c; a ^= c >> 35;
        b -= c; b -= a; b ^= a << 49;
        c -= a; c -= b; c ^= b >> 11;
        a -= b; a -= c; a ^= c >> 12;
        b -= c; b -= a; b ^= a << 18;
        c -= a; c -= b; c ^= b >> 22;
    }

    uint64_t Hash64::swapBytes(const uint64_t value) {
        return (value & 0x00000000000000FFULL) << 56 |
           (value & 0x000000000000FF00ULL) << 40 |
           (value & 0x0000000000FF0000ULL) << 24 |
           (value & 0x00000000FF000000ULL) << 8  |
           (value & 0x000000FF00000000ULL) >> 8  |
           (value & 0x0000FF0000000000ULL) >> 24|
           (value & 0x00FF000000000000ULL) >> 40|
           (value & 0xFF00000000000000ULL) >> 56;
    }
}
