#ifndef PETROLENGINE_DDSPARSER_HPP
#define PETROLENGINE_DDSPARSER_HPP
#include <cstdint>
#include <optional>
#include <span>

namespace render {

    struct PixelFormat {
        uint32_t size;
        uint32_t flags;
        uint32_t fourCC;
        uint32_t rgbBitCount;
        uint32_t rBitMask;
        uint32_t gBitMask;
        uint32_t bBitMask;
        uint32_t aBitMask;
    };
    struct DDSHeader {
        uint32_t magic;
        uint32_t size;
        uint32_t flags;
        uint32_t height;
        uint32_t width;
        uint32_t pitchOrLinearSize;
        uint32_t depth;
        uint32_t mipMapCount;
        uint32_t reserved1[11];
        PixelFormat pixelFormat;
        uint32_t caps;
        uint32_t caps2;
        uint32_t caps3;
        uint32_t caps4;
        uint32_t reserved2;
    };

    struct DDSData {
        uint32_t width;
        uint32_t height;
        uint32_t mipCount;
        PixelFormat pixelFormat;
        const uint8_t* data;
        size_t dataSize;
    };

    std::optional<DDSData> parseDDS(std::span<const uint8_t> data);
}

#endif
