#include "MD5.hpp"

#include <iomanip>
#include <sstream>

namespace core::math {

    static constexpr uint32_t S[] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
    };

    static constexpr uint32_t T[] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee,
        0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
        0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa,
        0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
        0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
        0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05,
        0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039,
        0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
        0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391
    };

    static uint32_t left_rotate(uint32_t n, uint32_t b) {
        return (n << b) | (n >> (32 - b));
    }

    static void write_le32(uint8_t* dst, uint32_t v) {
        dst[0] = v & 0xFF;
        dst[1] = v >> 8 & 0xFF;
        dst[2] = v >> 16 & 0xFF;
        dst[3] = v >> 24 & 0xFF;
    }

    std::array<uint8_t, 16> md5_bytes(const uint8_t* data, size_t len) {
        uint32_t a0 = 0x67452301;
        uint32_t b0 = 0xefcdab89;
        uint32_t c0 = 0x98badcfe;
        uint32_t d0 = 0x10325476;

        const uint64_t orig_bits = len * 8;

        std::vector buf(data, data + len);
        buf.push_back(0x80);
        while (buf.size() % 64 != 56)
            buf.push_back(0);
        for (int i = 0; i < 8; ++i)
            buf.push_back(static_cast<uint8_t>(orig_bits >> (i * 8)));

        for (size_t offset = 0; offset < buf.size(); offset += 64) {
            uint32_t M[16];
            for (int j = 0; j < 16; ++j) {
                M[j] = static_cast<uint32_t>(buf[offset + j * 4])
                     | static_cast<uint32_t>(buf[offset + j * 4 + 1]) << 8
                     | static_cast<uint32_t>(buf[offset + j * 4 + 2]) << 16
                     | static_cast<uint32_t>(buf[offset + j * 4 + 3]) << 24;
            }

            uint32_t A = a0, B = b0, C = c0, D = d0;

            for (int j = 0; j < 64; ++j) {
                uint32_t f;
                int g;

                if (j < 16) {
                    f = (B & C) | (~B & D);
                    g = j;
                } else if (j < 32) {
                    f = (D & B) | (~D & C);
                    g = (5 * j + 1) % 16;
                } else if (j < 48) {
                    f = B ^ C ^ D;
                    g = (3 * j + 5) % 16;
                } else {
                    f = C ^ (B | ~D);
                    g = (7 * j) % 16;
                }

                const uint32_t tmp = D;

                D = C;
                C = B;
                B = B + left_rotate(A + f + T[j] + M[g], S[j]);
                A = tmp;
            }

            a0 += A;
            b0 += B;
            c0 += C;
            d0 += D;
        }

        std::array<uint8_t, 16> result{};
        write_le32(&result[0], a0);
        write_le32(&result[4], b0);
        write_le32(&result[8], c0);
        write_le32(&result[12], d0);
        return result;
    }

    std::array<uint8_t, 16> md5_bytes(const std::vector<uint8_t>& data) {
        return md5_bytes(data.data(), data.size());
    }

    std::string md5_hash(const std::string &input) {
        auto bytes = md5_bytes(reinterpret_cast<const uint8_t*>(input.data()), input.size());
        std::ostringstream result;
        for (const uint8_t b : bytes)
            result << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(b);
        return result.str();
    }

}
