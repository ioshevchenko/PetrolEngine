#ifndef PETROLENGINE_BINARYREADER_H
#define PETROLENGINE_BINARYREADER_H

#include <cstdint>
#include <cstring>
#include <vector>

namespace core {

    inline uint8_t readU8(const uint8_t *&ptr) {
        return *ptr++;
    }

    inline int16_t readI16(const uint8_t *&ptr) {
        auto v = static_cast<int16_t>(ptr[0] | (ptr[1] << 8));
        ptr += 2;
        return v;
    }

    inline uint32_t readU32(const uint8_t *&ptr) {
        const auto v = static_cast<uint32_t>(ptr[0] | (ptr[1] << 8) | (ptr[2] << 16) | (ptr[3] << 24));
        ptr += 4;
        return v;
    }

    inline int32_t readI32(const uint8_t *&ptr) {
        const auto v = ptr[0] | ptr[1] << 8 | ptr[2] << 16 | ptr[3] << 24;
        ptr += 4;
        return v;
    }

    inline float readF32(const uint8_t *&ptr) {
        const uint32_t bits = ptr[0] | (ptr[1] << 8) | (ptr[2] << 16) | (ptr[3] << 24);
        float v;
        std::memcpy(&v, &bits, 4);
        ptr += 4;
        return v;
    }

    inline void writeU8(std::vector<uint8_t> &buf, uint8_t v) {
        buf.push_back(v);
    }

    inline void writeI16(std::vector<uint8_t> &buf, int16_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    }

    inline void writeU32(std::vector<uint8_t> &buf, uint32_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    }

    inline void writeI32(std::vector<uint8_t> &buf, int32_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    }

    inline void writeF32(std::vector<uint8_t> &buf, float v) {
        uint32_t bits;
        std::memcpy(&bits, &v, 4);
        writeI32(buf, static_cast<int32_t>(bits));
    }

}

#endif
